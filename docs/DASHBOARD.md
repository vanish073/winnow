# Dashboard (S12)

Written before the code and before any gate run. Changes after a run are added below with the reason
and are never edits of what was written before.

S12 builds the design system, the event inbox and the clip player. The map, search, incident
reports, charts and demo mode are S13 (`docs/PLAN.md`).

## 1. Design system

Angular (standalone components, signals), Angular CDK for accessible primitives, Tailwind v4. Tokens
are CSS custom properties in `web/src/styles/tokens.css`. Components use semantic tokens only, never
raw colours.

- **Character:** an instrument panel for people who review footage all day. It is quiet: neutral
  surfaces, one accent, and colour reserved for meaning (severity, verdict, object class). Video is
  the brightest thing on the screen.
- **Colour:**
  - **Primitives:** a neutral ramp with a slight blue cast, one accent, and status hues.
  - **Semantic roles:** `bg`, `surface`, `surface-raised`, `border`, `text`, `text-muted`, `accent`,
    `focus`, and `danger`/`warn`/`ok`/`info` with an `-subtle` background each.
  - **Light and dark:** dark mode follows `prefers-color-scheme`, with a manual override (system,
    light, dark) stored in `localStorage`.
  - **Contrast:** every text/background pair in both themes meets WCAG AA. Body text needs 4.5:1;
    large text and UI glyphs need 3:1. A unit test computes the contrast ratios from the token file.
- **Verdict and alert colours:**
  - `confirmed`: danger;
  - `driver` (button): warn;
  - `rejected`: neutral;
  - `pending`: info.
  - A verdict is never shown by colour alone; it always has a label or icon too.
- **Object classes:** 9 overlay colours, one per detector class. They are distinguishable from
  each other and readable on video, because each box is drawn with a dark halo under a 2 px stroke.
- **Type:** the system UI stack, with tabular numerals for times, scores and sizes. A modular scale
  from 12 to 30 px and two weights.
- **Space and shape:** Tailwind's 4 px spacing scale, radii 4/8/12 px, two elevations.
- **Motion:** 120-200 ms for state changes only. Under `prefers-reduced-motion` there is none.
- **Accessibility:**
  - Everything works from the keyboard, with a visible focus ring.
  - The player has keyboard controls: space plays/pauses, `,` and `.` step one frame, and the arrow
    keys seek 1 s.
  - Live updates are announced politely through an `aria-live` region.

## 2. Pages

- **Inbox** (`/`): clips newest first. Each row shows:
  - the verdict or alert kind;
  - the vehicle;
  - the time;
  - the edge's value and the verifier's score;
  - the event types in the clip.

  Filters: all, confirmed, driver, rejected, pending. New alerts arrive over the SSE stream and are
  inserted at the top without a reload. The URL holds the filter, so a view can be shared.
- **Clip** (`/clips/:id`):
  - the player with overlays;
  - a timeline under it, with the clip's risk events as spans and the trigger times as ticks;
  - the track list (class, frames, peak risk), where selecting a track highlights it in the player;
  - the verdict and why (score against the threshold, config version);
  - the clip's meta.

## 3. API (ingest, S3 + Postgres mode)

| Endpoint | Returns |
|---|---|
| `GET /v1/clips?before=&limit=&filter=` | `{clips: [ClipSummary], next}`, newest first, keyset paging on `(created_at, id)` |
| `GET /v1/clips/{id}` | `ClipDetail`: the summary plus meta (window, triggers, events, track summaries), verification, alerts |
| `GET /v1/clips/{id}/video` | `302` to a presigned S3 GET URL (10 min) for the blurred clip |
| `GET /v1/clips/{id}/dets` | the verifier's detections as JSON lines: first the replay's `video` line (`{width, height, fps, names}`), then one line per sampled frame (`{t, boxes, tracks, risk}`); `404` until verified |

- **Where the detections come from:** the verifier already has them. From S12 it stores them for
  every clip at `dets/<clip>.jsonl` and records the key in `verifications.dets_key` (migration 003).
  Clips verified before that have no detections, and the player says so.
- **CORS:** allowed origins come from `WINNOW_CORS_ORIGINS`. In development, the Angular dev server
  proxies `/v1` instead.

## 4. Overlay sync

The detections were made by `winnow_edge replay` of the blurred clip, the same file the browser plays.
Their `t` is the frame's presentation time from the edge's demuxer, measured from the start of the
clip. The player:

1. Draws on a `<canvas>` laid exactly over the video's content box. The content box is the video
   element's box minus the `object-fit: contain` letterbox. The canvas is sized in device pixels.
2. Redraws from `requestVideoFrameCallback`, using `metadata.mediaTime`, the presentation time of
   the frame being shown. It never uses `currentTime`, which runs ahead of the displayed frame.
   The callback also fires for the frame a seek presents. Browsers without it redraw on `seeked`
   instead; with it, `seeked` is not used, so it cannot race the real `mediaTime` (bug 65).
3. Picks the sample with the largest `t <= mediaTime + h`, where `h` is half a frame (`0.5 / fps`).
   The sample is held until the next one. If it is older than one detection interval plus `h`
   (more than 0.2 s + `h` at 5 fps), nothing is drawn rather than a stale box.
4. Draws confirmed tracks with their id and class colour, and unmatched detections thinner. A
   selected track is drawn thicker and the rest dimmed.

Frame stepping seeks to `(n + 0.5) / fps`, the middle of frame `n`, so the frame shown is not left to
rounding. The target is clamped to `floor(duration × fps)` and the seek never passes the duration:
a file's duration may end at its last frame's start or its end, and a seek to the duration shows the
last frame either way (bug 65). The frame rate comes from the detections file's `video` line (30 for the reference encoding).

## 5. Gate: the player draws boxes in sync, frame by frame

**Test drive** (`eval/winnow_eval/make_sync_drive.py`):
- 60 s at 1280×720 and 30 fps, at the reference encoding (H.264, 1 s GOP).
- Each frame shows its index as a 16-bit barcode: 16 blocks of 40×40 px, black or white, at the top
  left, and a second copy at the bottom right (bug 66: this said top right).
- A filled box of 120×80 px moves on a Lissajous path at up to 8 px per frame. Being one frame off
  therefore moves the box by up to 8 px.
- The path, the box position for every frame index, is written next to the video as JSON.

**Through the real path:**
1. `winnow_edge replay` with clips and blur on, plus `--button-at 30`, cuts one clip and blurs it
   (libx264 re-encode, as in the field).
2. `winnow_edge replay --speed 0 --detect-fps 30` of the blurred clip, as the verifier runs it but
   at the full frame rate, gives a `t` for every frame. Every decoded frame must be detected.
3. ffmpeg decodes the blurred clip and reads the barcode of every frame, which maps frame `i` to
   source index `b_i`.
4. The gate's detections file pairs each `t_i` with the box of `b_i` from the path.

So the browser gets the edge's own timestamps and the true box for each frame. An offset anywhere in
the chain (edit list, start time, re-encode, rounding) shows up as a box in the wrong place.

**In the browser:** headless Chromium (Playwright) plays the H.264 clip. The app loads the clip and
detections from a static fixture with the API's shapes, in the form that S13's demo mode will also
use. The viewport shows the video at 1280×720, so 1 CSS px is 1 video px and the device scale is 1.

- **Stepping:** step through every frame of the clip with the `.` key. At each frame, take a
  screenshot, then:
  - read the barcode from the video pixels in the screenshot;
  - find the overlay box by its stroke colour.

  **Pass:**
  - the barcode decodes, and the overlay's `data-frame-index` equals it;
  - the overlay box edges are within 2 px of the path's box for that barcode.

  This must hold on **every** frame.
- **Playback at 1×:** the page records, on each `requestVideoFrameCallback`:
  - the barcode, read by drawing the video into an offscreen canvas;
  - the index of the sample the overlay drew.

  **Pass:** they are equal on every callback. Frames the browser skipped are counted, not failed.
- **Real clip:** a clip verified in S11, with the YOLO11m detections, is rendered in light and dark
  mode for a visual check. These screenshots are not committed (Nexar footage).

The gate fails if any check fails. A failure is recorded in `docs/BUGS.md` and the gate is rerun
after the fix.

**Added after the first full run (bug 65), before the rerun:**
- the stage's four corners must be visible (hit-tested), not only its box sized 1280×720;
- a frame the player does not reach within 20 s is a recorded failure, and stepping stops there;
- the fixture builder refuses a replay `video` line whose rate is not the drive's 30 fps.

**Added after the second full run (bug 67), before the third:** the playback check compares the
sample drawn with the frame at the callback's `mediaTime`, the player's contract. The barcode,
copied after the callback starts, must not be earlier than that frame; a later barcode is counted as
capture lag and reported, not failed. Only the two barcode strips are copied, not the whole frame.

**Added after the third run (bug 68), before the fourth:** the frame is copied once, at a quarter
size, not as two strips: two copies can catch two different frames.

**Run 5:** run 4 passed. Bug 69 then changed how the player steps, so the gate is run again on the
final player, unchanged. Run 5 passed; the rest of bug 69 then changed the player again, so run 6,
on the final player and unchanged, is the recorded result.

## 6. Other tests

- **Unit tests (vitest):**
  - sample selection: hold, the stale cut-off, the half-frame boundary, exact matches;
  - mapping between the content box and the canvas: letterbox and pillarbox;
  - token contrast;
  - parsing of the detections and the API shapes.
- **Go tests against the stack:** paging and filters, the detail join, the presigned redirect, a
  `404` for unknown ids and unverified detections, and the CORS allowlist.
- **Playwright:** the inbox renders a fixture and inserts a streamed alert; light and dark
  screenshots of both pages are checked into `web/e2e/screens/` (synthetic data only).

## 7. S18: a design polish pass (written before the change)

The user asked for a design pass over the dashboard with the unslop method (an audit of signs of
generated-looking UI, then fixes in a fixed order), and chose **polish plus a new typeface**
(2026-12-19). The audit, from screenshots of the four public pages in light and dark mode and from
the code, found a mostly designed screen with these signs, which are all this pass changes:

1. Uppercase, letter-spaced labels in 15 places: table headers, search facet titles, the result
   count, the clip page's panel headings, and the snapshot, synthetic and new tags.
2. Status badges in bold uppercase (`▲ CONFIRMED`) on every page.
3. Hierarchy carried by weight: 43 uses of 600.
4. The accent spent on a control: the inbox's active filter is a solid accent block, while the
   navigation and the evaluation page mark the same state with a quiet surface step.
5. The evaluation chart's text grows with the window: the SVG is drawn in a 720 × 360 viewBox and
   stretched to the card's width, so at 1440 px wide its 11 px tick labels render at about 21 px and
   the chart is about 680 px tall (bug 92).
6. Two time formats: the received time is in the browser's locale (`Dec 17 09:00:55 PM`), the
   recorded time is `20 Nov 2026, 09:03 (UTC+05:30)`.
7. An amber `illustrative position` tag on every search result, under a map that already says so.
8. The demo notice is a full-width amber band, the loudest thing on every page.
9. Off-scale spacing values, to be checked against the 4 px grid.
10. The type is the system UI stack, which was not chosen for the product.

**Direction.** Winnow decides on the vehicle which dashcam clips are worth uploading, and a cloud
verifier confirms or rejects each one, for whoever reviews a fleet's safety events. Character:
exact, sober, instrument-like (section 1). The video and the recall chart are the two places with
colour; everything around them gets quieter. The verdict glyph (▲ confirmed, − rejected) stays as
the one recurring mark.

**Changes:**
- **Type:** IBM Plex Sans for the interface and IBM Plex Mono for ids and figures where mono is
  already used, self-hosted from the Fontsource packages (`@fontsource/ibm-plex-sans`,
  `@fontsource/ibm-plex-mono`, SIL Open Font License 1.1), Latin subset only, weights 400 and 500
  (and 600 for Sans, kept for rare emphasis). The system stack stays as the fallback. Section 1's
  "the system UI stack" becomes this; the scale (12 to 30 px) and tabular numerals stay.
- **Labels:** sentence case at normal tracking everywhere; headings 500 instead of 600; badges and
  tags in sentence case with their glyphs and colours unchanged (a verdict still never relies on
  colour alone).
- **Inbox filter:** the active filter gets the raised surface and primary text, like the other
  segmented controls.
- **Chart:** the SVG's width follows its container (measured), so one viewBox unit is one CSS pixel
  and its text renders at the type scale; the height stays 360. Geometry, data, colours, the hover
  readout and the line paths' attributes are unchanged.
- **Times:** `fmtWhen` gives a 24-hour time in the browser's time zone, with the date written as
  `17 Dec 2026` when it is not today, matching `fmtRecorded`'s order. What each time means does
  not change.
- **Illustrative positions:** the label stays on every row and in the clip panel, word for word, as
  muted text rather than an amber tag. The map's note and the demo notice keep saying it too.
- **Demo notice:** same words, the same licence link and attribution, on the raised neutral surface
  with a hairline, its "Demo mode" lead in the warning colour.
- **Spacing:** off-scale values move to the 4 px grid where they are not exact centring.

**Not changed:** what each page shows, the order of sections, the colour tokens and their contrast
test, the player and overlay code (so the frame-sync gate of section 5 is not re-run), every licence,
attribution and "illustrative" statement, and the demo data. The release video and the README
figures show the S17 look; they are not re-recorded in S18.

**Gate, before the PR is merged:**
- unit tests (vitest), including the token contrast test and new `fmtWhen` tests;
- the Playwright suites: inbox (which rewrites `web/e2e/screens/`), eval, and the demo walkthrough
  in demo mode (static snapshot) and against a local `make demo` stack, with `WINNOW_M5_OUT` set
  outside `test-results/` (bug 90);
- the production build, with the font files in its output and no request to a font host;
- screenshots of the four pages in light and dark mode, looked at against this audit.

**After the merge:** Vercel builds `main`; the public walkthrough runs once with a Playwright trace
(the procedure from bug 91), and every run is recorded.

### 7.1 Amendment: the full redesign (written before the change)

After seeing the polish (PR #16, not merged), the user asked for the full redesign (2026-12-20) and
chose the direction **"night-shift desk"**. Everything in section 7 stays; this adds:

- **Direction.** Character and product as in section 7. World: a review desk at night, instrument
  panels and dashcam footage. Moments: the video with its boxes, the recall chart, and a new verdict
  gauge. Signature: the verdict gauge, the score drawn against its threshold, used wherever a
  verdict is shown with its score.
- **Colour.** A graphite neutral ramp (near-zero chroma) for every surface in both themes,
  designed dark first: a sunken step for the sidebar, background, surface, raised, a hairline
  border, two text roles. One accent, **signal cyan** taken from the overlay's car colour, in the
  chrome only for the current page, the selection, focus and the Winnow series. Status colours
  (danger, warn, ok, info, neutral) keep their meanings. On dark, depth comes from surface steps,
  not shadows. Every text pair stays in the contrast test; new pairs: the accent and the chart's
  Winnow line on the surface (3:1 for the line, 4.5:1 for text).
- **Shell.** A left sidebar (240 px) on wide screens with the wordmark, the three pages with line
  icons, and at its foot the data source (live, snapshot) and the theme switch; on narrow screens
  the same element is a top bar. The demo notice moves into the content column, same words, link
  and attribution, and keeps its `demo-banner` test id.
- **Inbox.** A row of four figures above the table: clips, confirmed, rejected, pending. They come
  from the search API's status facet over all clips (the same counts as the search page), so they
  do not depend on the inbox filter or paging; if the call fails they show a dash. The verifier
  column draws the verdict gauge: a 0-1 track, the score as a bar, a tick at the threshold, the
  score as text, and the threshold in the accessible name. The filter, rows, test ids and data
  attributes stay.
- **Clip page.** The verdict panel leads with a larger gauge; the panels lose their shadows; the
  layout, the player and the overlay code do not change.
- **Evaluation.** The Winnow line takes the accent; frame difference and random keep their colours.
  The chart's geometry, data and stroke widths do not change.
- **Theme.** The system setting still decides by default (section 1); the redesign is drawn for
  dark first and checked in both.

**Gate:** as section 7, plus unit tests for the gauge's geometry, and screenshots of the four pages
in both themes and at 390 px wide (the top-bar layout), looked at before the PR is updated.

### 7.2 Amendment: a product-site look (written before the change)

After seeing the night-shift redesign, the user asked for a "more professional" look "like Apple or
Microsoft websites" (2026-12-20). That names a style, not a product to copy: no logo, name, icon or
artwork of either company is used. Sections 7 and 7.1 stay except where this replaces them:

- **Light first.** A near-white page (a cool grey, like paper under daylight), white cards, near-black
  text, one clear **blue** accent for links, the current page, selection, focus and the Winnow line.
  Dark mode keeps the same structure on near-black, with a brighter blue. Status colours keep their
  meanings. Every text pair stays in the contrast test.
- **Type.** Inter (Fontsource, SIL OFL 1.1, Latin, 400/500/600) replaces IBM Plex Sans; IBM Plex Mono
  stays for ids. Page titles are large (36 px, 600, tracking -0.02em) over a lead line at 18 px; the
  rest of the scale is unchanged.
- **Shell.** A slim top bar again (52 px, translucent over the page, hairline below), with the
  wordmark, the three pages and the theme switch; content centred at up to 1200 px with wide margins.
  The sidebar of 7.1 goes. The `Main` navigation keeps one current page (bug 93).
- **Shape.** Cards 18 px radius; segmented controls, filter buttons, badges and small buttons as
  pills, with a white thumb on a grey track for the selected segment; tables with airy rows and a
  plain header.
- **Kept from 7.1:** the inbox's four figures from the search API, the verdict gauge, the clip page's
  verdict panel, the phone table layout, bugs 92 and 93's fixes and tests.
- **Test change, before the run:** the theme test (`inbox.spec.ts`) reads the expected backgrounds
  from `tokens.css` instead of hard-coding them, so a palette change does not need a test edit.

**Gate:** as 7.1.

### 7.3 Amendment: a product home page (written before the change)

The user asked for a "proper Apple-like site" and chose **a product home page** (2026-12-20). It
borrows the style of a product page, not any company's page, name or artwork.

- **Route.** The home page is `/`; the inbox moves to `/inbox` (its `?filter=` unchanged). The top
  bar gains "Overview" first; the wordmark links home. Every link and test that meant the inbox at
  `/` moves to `/inbox`: the clip page's back link, the inbox e2e, and the walkthrough's step 1.
- **Content: only facts the repository already states**, in this order:
  1. A hero: the product's one-line promise from the README ("the seconds of video worth sending"),
     a lead sentence, a primary button to the inbox and a secondary link to the evaluation; under it
     a real demo clip playing large (the most recent confirmed clip from the data source, muted,
     looping, paused under `prefers-reduced-motion`), with a caption crediting Nexar and its licence
     and saying faces and plates were blurred on the vehicle. The caption shows whatever the source,
     so the credit is there in live mode too.
  2. The result in large figures, **read from `eval-data/nexar-test.json`** (the committed test-split
     result), not typed in: Winnow's recall at 5% and 10% of bytes against frame differencing and
     random windows, with the split, clip and event counts, and that the split was run once.
  3. One sentence of limits from the README (the edge alone sends about 50 false clips per 8 h
     vehicle-day at the 5% point; the verifier sits behind it), with a link to the evaluation page.
  4. Three sections: on the vehicle, in the cloud (with the verdict gauge of that same clip), and
     search and review, each linking into the dashboard.
- **Type.** The interface family becomes the system stack first on Apple devices
  (`-apple-system, BlinkMacSystemFont`), so Macs and iPhones show their own system face, then Inter
  for everything else. Apple's font files are not bundled: their licence does not allow it.
- **Not changed:** the dashboard pages' content, the data, the player and overlay code.

**Gate:** as 7.2, plus an e2e test of the home page: its figures equal the values in
`nexar-test.json`, its clip is a confirmed one, the Nexar credit is visible, and its buttons reach
the inbox and the evaluation.

### 7.4 Amendment: the dashboard pages in the same style (written before the change)

The user liked the home page and said the dashboard pages still look generated (2026-12-20). An
unslop audit of the inbox, clip, search and evaluation pages found: four equal stat cards in a row;
a full pill on nearly everything (status, event chips, filters, theme switch); a large demo-notice
card on top of every page; four boxed filter cards on search; result rows with unaligned columns;
red outlined event chips; no footage in any list.

**Direction.** Product: Winnow shows a fleet reviewer which dashcam clips a vehicle sent and whether
the cloud model confirmed them. Character: calm, exact, matter-of-fact. World: the dashcam's own
footage on a reviewer's desk, laid out like an app-style product page (grouped white sections on a
grey page, hairline separators, segmented controls, a chevron on each row). Moment: a still frame of
each clip's real footage as the row's thumbnail. Signature: the score-against-threshold gauge, used
the same way everywhere.

- **Shell.** The demo notice becomes a slim centred strip under the top bar, with the same words and
  licence link. The theme switch and every filter become segmented controls (12 px track, 10 px
  thumb); nav links are plain text.
- **Status.** A coloured glyph and word, no tinted pill; the word is kept, so status is never colour
  alone.
- **Inbox.** The four figures sit in one grouped section split by hairlines. Each row: a thumbnail,
  the vehicle with its events as quiet text, received, status, the gauge, edge, size, and a chevron.
  The row stays one link.
- **Thumbnails.** A muted `<video preload="metadata">` at 1 s of the clip itself (no new files, the
  same URL the player uses; the demo videos keep their index at the front, so only a small range is
  read). Decorative: hidden from assistive technology, never focusable.
- **Search.** The filters sit in one grouped section, split by hairlines; results are aligned
  columns with a thumbnail, as in the inbox.
- **Clip.** Events are quiet buttons with a dot; the details panels are grouped rows with the label
  left and the value right; the report's actions are text buttons.
- **Evaluation.** Segmented controls as above; the chart and tables unchanged.
- **Not changed:** the data, the words of the report, the player and its overlay, every test id.

**Gate:** as 7.3.

**7.4, amended (user, 2026-12-20): no coloured dots.** The dots beside the inbox figures, the
"Demo snapshot" label, the live state and the clip page's events are removed; the words stay. The
track swatches become short colour lines (they key the overlay's box colours). The pending status
glyph becomes a small clock. Map markers and the chart's points stay: they are data.

**7.4, amended (bug 98, 2026-12-20, written before the change): a thumbnail reads at most 256 KB.**
On the public site, at about 10 Mbit/s, each thumbnail downloaded 0.1 to 4.9 MB of its clip (the
browser reads ahead of the seek), 3 of 10 never drew within their 15 s, and the search page's
thumbnails held the connection long enough that the evaluation page's code took over 5 s. The
claim above that "only a small range is read" was never measured.
- **What is read.** The first 256 KB of the clip, with one `Range: bytes=0-262143` request to the
  same URL the player uses. The frame drawn is the clip's first frame (0 s, about 15 s before the
  event), not 1 s. Every clip the edge has cut so far has its index and first frame inside the first
  87 KB (31 of 31 sizing clips for section 10 of `docs/RELEASE.md`, mean 57 KB), so 256 KB is about
  three times the largest. Those bytes are decoded from memory and drawn once; nothing else of the
  clip is requested.
- **When.** Only once the row is near the viewport, two at a time, as before.
- **If the frame cannot be drawn** (a clip whose first frame is beyond 256 KB, a server that ignores
  the range, an error): the thumbnail stays the plain dark frame. A server that ignores the range and
  sends the whole file is cut off after 256 KB.
- **Gate.** The e2e thumbnail test also counts the bytes of every video response on the inbox and
  fails if any thumbnail reads more than 256 KB or if anything requests a clip beyond that. It runs
  once more with the network throttled to 10 Mbit/s and 40 ms, where every row must draw within 15 s.
  After the merge, the public walkthrough is run again, with a trace, every run recorded.

### 7.5 Amendment: the tab icon (user, 2026-12-21, written before the change)

The browser tab still shows Angular's stock icon (`web/public/favicon.ico` from the project template,
never replaced). The user asked for a better one.

- **The mark.** A funnel with one dot below it: a drive goes in, one clip comes out. It replaces the
  plain funnel beside the name in the top bar, so the tab and the page carry the same mark. In the
  top bar the funnel takes the text colour and the dot the accent. In the tab icon it sits on a
  rounded tile of the stage colour (`--stage`, the dark behind the video), the funnel in `--on-stage`
  and the dot in the dark theme's accent, so it reads on light and dark tab bars alike. Flat, one
  colour per shape: no gradient, glow or shadow.
- **Files.** `icon.svg` (the tile, for browsers that take SVG icons), `favicon.ico` (16, 32 and 48 px,
  drawn from the same SVG) and `apple-touch-icon.png` (180 px, full-bleed, for home screens). The
  PNGs are rendered from the SVG by a script kept in the repo, so they can be made again.
- **Not changed:** the name, the words, the colours, any page.
- **Gate.** An e2e test: the page links the SVG and ICO icons, each is served with the right type, the
  ICO holds 16, 32 and 48 px images and is not the template's file, the SVG holds no gradient or
  filter. Vitest and the full Playwright suite pass, CI passes. After the merge, the public site
  serves the new icons.

**7.5, amended (user, 2026-12-21, written before the change): a bolder mark in the style of Meta's.**
The user found the tile icon "kinda mid" and asked for one "like Meta's". What is taken is the
style only: one bold, rounded, continuous line standing on its own (no tile), in one hue with a
light-to-deep shift along it. Meta's shape, name and colours are not used.
- **The mark.** A "W" drawn as one smooth wave with round ends: the product's initial, and a signal
  trace. Stroke 4.5 of 32. It runs from the dark theme's accent (`#52a9fe`) on the left to the light
  theme's accent (`#0b66d6`) on the right: one linear gradient between the two accent tokens, the
  only gradient allowed in it. Transparent around it, so it stands on the tab bar itself.
- **Top bar:** the same wave beside the name, in place of the funnel.
- **Home-screen icon** (180 px): the wave on the light page background, full-bleed.
- **Gate.** As 7.5, except the SVG test: exactly one `linearGradient`, its stops only the two accent
  colours; no filter, no opacity, no tile (`rect`). Checked by eye on light and dark tab bars at 16
  and 32 px before the PR.

### 7.6 A tab opened before a deploy (bug 103, user, 2026-12-21, written before the change)

The user reported that buttons on the deployed site did nothing. On a fresh load every control works
(checked on the public site at 1280 and 390 px: navigation, theme, play, events, report actions,
filters). But each page's code is a separately loaded file whose name changes with every build, and
the site answered a request for a file that no longer exists with `index.html` (200, `text/html`), the
catch-all rewrite meant for page URLs. So in a tab opened before a deploy, following a link to a page
whose code had not loaded yet failed silently: the browser refused the HTML as code and the router
stayed put.

- **Missing files are 404.** The catch-all rewrite in `web/vercel.json` no longer applies to paths
  that end in a file extension, so a missing `.js`, `.css` or other file gets Vercel's 404, not the
  page.
- **A page whose code fails to load is opened by a full page load.** When the router's navigation
  fails because a page's code could not be loaded, the app loads that URL afresh, which fetches the
  current build. At most once per URL within 10 seconds (remembered in `sessionStorage`), so a file
  that is really missing gives an error, not a reload loop.
- **Gate.** Unit tests for recognising the error (Chromium, Firefox and Safari wordings) and for the
  once-only rule. An e2e test that loads the app, makes the next page's code file answer 404 once,
  follows a link and expects that page to open by a full load. Vitest, the full Playwright suite and
  CI pass. After the merge: on the public site, a file name from an earlier build answers 404, and
  the public walkthrough runs once more (every run recorded).

**7.6, amended (2026-12-21, written before the change): the page routes are listed.** After the merge
(`e21533d`), the public site still answered every missing file with `index.html`, also file names
that had never existed: Vercel did not apply the rewrite's lookahead for a file extension as a
JavaScript regular expression does (the unit test checked the pattern with JavaScript's). The app's
half of the fix is live (the deployed code holds the reload, and its e2e test covers a server that
answers with `index.html`).
- **The rewrite names the app's pages** instead of excluding files: `/inbox`, `/search`, `/eval` and
  `/clips/<id>` get `index.html`; `/` is the index file itself. Every other path is served from the
  build or is Vercel's 404, so a missing code file is a 404. A made-up page path is now a 404 too,
  where the app used to send it home; the app's own links never make one.
- **Gate.** The unit test checks the listed routes. After the merge, on the public site: an old code
  file, a made-up file and a made-up page path answer 404; `/`, `/inbox?filter=confirmed`, `/search`,
  `/eval` and a clip page answer the app; the demo snapshot and evaluation data are served. The
  public walkthrough then runs, every run recorded.

**7.6, amended again (2026-12-21, written before the change): no framework preset.** After the
listed routes merged (`a68615f`), every path still answered `index.html`, made-up ones too, with no
catch-all left in `web/vercel.json`. The fallback is Vercel's own: the project is detected as Angular,
and Vercel's Angular preset adds default routes after the project's, "filesystem, then `/(.*)` to
`/index.html`" (`packages/frameworks/src/frameworks.ts` in Vercel's public repository, read
2026-12-21). So neither rewrite change could make a 404.
- **`"framework": null`** in `web/vercel.json`, Vercel's "Other" preset, which adds no routes. The
  build, install and output settings are already explicit in the same file, so the build is unchanged.
  The listed page routes then decide alone.
- **Gate.** As the first amendment's after-merge checks, plus the unit test asserting the setting.
  If the site fails any check after the merge, the setting is reverted at once.

### 7.7 Scroll effects on the home page (user, 2026-12-21, written before the change)

The user asked for effects that happen as you scroll, as on Apple's product pages. The ideas are
taken, not any page: no Apple layout, words, images or assets.

- **Where.** The home page only. The dashboard pages (inbox, search, clip, evaluation) stay still:
  people work in them, and motion there would get in the way.
- **What,** all tied to the scroll position, so nothing moves unless the reader scrolls:
  1. *The opening recedes:* as it scrolls off the top, the hero text fades to 30% and lifts 48 px.
  2. *The video grows into place:* it enters at 90% of its size and reaches full size when it is about
     a third of the way into the view.
  3. *Sections rise in:* section headings, the result's figures and the three cards fade in and rise
     40 px as they enter; the cards one after another.
- **How.** CSS scroll-driven animations (`animation-timeline: view()`), no script, no scroll
  listeners. Only `opacity` and `transform` are animated. Where the browser lacks them (Firefox
  today) or the reader asks for reduced motion, nothing animates and everything is in its final
  state.
- **Gate.** An e2e test: in Chromium each marked element has a scroll-driven animation; a section
  below the fold reaches full opacity once scrolled into view; with reduced motion emulated there is
  no animation at all. Frames at several scroll positions are looked at, in light and dark. Vitest,
  the full Playwright suite and CI pass. After the merge: the public site checked the same way.
