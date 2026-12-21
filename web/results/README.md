# S13 results: the M5 demo gate

**M5 passed** on data run 4 (2026-12-09), under the protocol in `docs/SEARCH.md` section 7 as changed
after data run 2. The data are Nexar `tune` clips with illustrative positions; the drive is synthetic.

| Check | Run 4 |
|---|---|
| Demo drive | 48 Nexar `tune` clips (mixed), 1836 s, 25 labelled events |
| Edge replay (`--speed 0`) | 810 s, 0 frames dropped; 6 clips cut, blurred and uploaded |
| Verifier batch | 6 verified in 647 s: 3 confirmed, 3 rejected |
| Positions | 6 of 6 placed, 6 of 6 labelled illustrative |
| Live walkthrough, steps 1-9 | **passed**, 33.0 s of browser time (limit 120 s) |
| Demo-mode walkthrough, steps 1 and 3-9 | **passed**, 17.8 s |
| Snapshot equivalence | **passed**: 42 queries over 6 clips, the same ids, order, facet counts and map points as the API |

The walkthrough's clip: confirmed, a "closing fast" event on a car; at the event's peak the overlay
drew four confirmed verifier tracks, three of them cars. Step 8's box held all 6 results, because the
step-6 filters (closing fast, car, morning) already matched every clip.

### Every run

| Run | Result | What it found | Files |
|---|---|---|---|
| Data 1 | stopped by hand | `demo_run.py` and the equivalence check read `search.json` in the wrong shape; stopped six minutes into the replay so its cleanup ran (bug 75) | none |
| Data 2 | failed | 8-minute drive at 1×: 13.2% of frames dropped, 1 clip, rejected. No confirmed clip to show (bug 77). The protocol changed to 30 minutes at `--speed 0`, by the project owner's decision | `m5-run2-data.json` |
| Data 3 | ran | 6 clips, 3 confirmed | (same numbers as run 4) |
| Walkthrough on data 3, live | failed at step 2 | the test's row locator was wrong; the app had shown and announced the report (bug 80). Step 2 cannot repeat on that stack, so the gate needed a new data run | `m5-run3-live.json` |
| Walkthrough on data 3, demo | failed at step 7 | the map never loaded in the built app (bug 78); equivalence passed | `m5-run3-demo.json` |
| Walkthrough on data 3, demo, after fixes | passed | a check before data run 4, 16.2 s; equivalence passed | `m5-run3-demo-b.json` |
| Data 4 | ran | the same output as run 3, to the held-back clip's hash | `m5-run4-data.json` |
| Walkthrough on data 4, live and demo | **passed** | the recorded result | `m5-run4-live.json`, `m5-run4-demo.json` |

The snapshot itself (Nexar clips) is not committed: `make demo-snapshot SNAPSHOT=<run>/snapshot`.

### S17: a demo of 10 clips (2026-12-17)

Protocol: `docs/RELEASE.md` section 9 (the drive length amended before the data run, bug 89).

| Check | S17 data run |
|---|---|
| Sizing replay (no upload) | 60-minute drive, 97 Nexar `tune` clips: 13 clips cut; the first 6 identical to run 4's |
| Demo drive | 80 Nexar `tune` clips (mixed), cut at exactly 2949 s, 41 labelled events |
| Edge replay (`--speed 0`) | 1062 s, 0 frames dropped; **10 clips** cut, blurred and uploaded |
| The first 6 | the same cut and trigger times as run 4, the same videos (same ids); detections, tracks, verdicts and positions identical; only times and alert ids differ |
| Verifier batch | 10 verified in 730 s: 5 confirmed, 5 rejected |
| Positions | 10 of 10 placed, 10 of 10 labelled illustrative |
| Live walkthrough, steps 1-9 | **passed**, 20.6 s (Playwright); its record is partial (bug 90) |
| Demo-mode walkthrough, steps 1 and 3-9 | **passed**, 23.9 s |
| Snapshot equivalence | **passed**: 58 queries over 10 clips |
| `make demo` from a fresh clone, steps 1 and 3-9 | **passed**, 17.5 s, step 2 skipped and named |
| Public link after the deploy, steps 1 and 3-9 | runs 1 and 2 **failed** (121.8 s, step 1 at 103.2 s; step 3's event span hidden after 5 s), run 3 **passed**, 20.4 s (bug 91) |

Files: `m5-s17-data.json`, `m5-s17-live.json` (partial), `m5-s17-demo.json`, `m5-s17-makedemo.json`, `m5-s17-public-run1.json` to `-run3.json`.

### S18: a design polish pass (2026-12-20)

Protocol: `docs/DASHBOARD.md` section 7. The demo data are S17's, unchanged.

| Check | S18 |
|---|---|
| Unit tests (vitest) | **88 passed**, including the new `fmtWhen` and `fmtRecorded` cases and the demo notice's contrast pair |
| Chart text (bug 92), `eval.spec.ts` | **passed** at 1920 and 1100 px; on the old code the chart was scaled 2.11× and 1.41×, and the test failed |
| Demo-mode walkthrough, steps 1 and 3-9 | **passed**, 16.4 s |
| Snapshot equivalence | **passed**: 58 queries over 10 clips |
| `make demo` from the working copy at `97cdd6f`, steps 1 and 3-9 | **passed**, 20.9 s; step 2 skipped and named (no vehicle uploading); the stack loaded the 10 clips |
| Frame-sync gate (ran with the full suite, not required by section 7) | **passed**: 600 of 600 frames, max box offset 0 px; playback 0 mismatches, capture lag on 2 callbacks (max 1 frame) |
| Production build | the 10 IBM Plex files (Latin, woff2 and woff) are in the output; no font host is requested |

Files: `m5-s18-demo.json`, `m5-s18-makedemo.json`, `sync-gate-s18.json`.

**Full redesign (section 7.1), 2026-12-20.** After the polish, the user asked for the full redesign
("night-shift desk"). Gate on the redesign:

| Check | Result |
|---|---|
| Unit tests (vitest) | **102 passed**: the gauge's geometry (4 new), the new contrast pairs (sidebar surface, accent on raised, the Winnow line 3:1) |
| Full Playwright suite, run 1 | 13 passed, **1 failed**: the theme test compares the page background with hard-coded token values, and still had the old ones. The test was updated to the new tokens; nothing in the app changed |
| Inbox suite after that change | **3 passed** |
| Full Playwright suite, run 2 | **14 passed**: demo walkthrough 17.0 s, 58 equivalence queries, the bug 92 and bug 93 checks, the frame-sync gate (600 of 600 frames, max offset 0 px; playback 0 mismatches) |
| Bug 93 check on the old shell | fails as expected (2 current links) |
| `make demo` from the working copy at `e746dc2`, steps 1 and 3-9 | **passed**, 22.4 s; step 2 skipped and named. The inbox's figures from the stack's API: 10 clips, 5 confirmed, 5 rejected, 0 pending, the same as the data |
| Screenshots | the four pages in light and dark at 1440 px, and at 390 px (top-bar layout); the phone inbox first overflowed (the top bar and the table) and was fixed before the gate |

Files: `m5-s18-full-demo-run1.json` (from run 1), `m5-s18-full-demo-run2.json`, `m5-s18-full-makedemo.json`, `sync-gate-s18-full.json`.

**Product-site look (section 7.2), 2026-12-20.** After the full redesign, the user asked for a "more
professional" look like Apple or Microsoft websites. Gate:

| Check | Result |
|---|---|
| Unit tests (vitest) | **102 passed** (the contrast test on the new palette: 62 of 62) |
| Full Playwright suite, run 1 | 13 passed, **1 failed**: the frame-sync gate's corner check found the 1:1 video clipped (bug 94) |
| Frame-sync gate after the fix | **passed**, 600 of 600 frames |
| Full Playwright suite, run 2 | **14 passed**: demo walkthrough 18.0 s, 58 equivalence queries, bugs 92 and 93's checks, the theme test now reading `tokens.css`, the frame-sync gate (600 of 600, max offset 0 px; playback 0 mismatches) |
| `make demo` from the working copy at `7220a4e`, steps 1 and 3-9 | **passed**, 18.8 s; step 2 skipped and named. Inbox figures from the stack's API: 10, 5, 5, 0 |
| Screenshots | the four pages in light and dark at 1440 px and at 390 px; the search facets' titles, the results header and the phone filter were fixed before the gate |

Files: `m5-s18-pro-demo-run1.json` (from run 1), `m5-s18-pro-demo-run2.json`, `m5-s18-pro-makedemo.json`, `sync-gate-s18-pro.json`.

**Product home page (section 7.3), 2026-12-20.** The user asked for a "proper Apple-like site" and
chose a product home page; the inbox moved to `/inbox`. Gate:

| Check | Result |
|---|---|
| Unit tests (vitest) | **104 passed** (2 new: the home figures are read from `nexar-test.json`, and a partial result shows none) |
| Full Playwright suite, run 1 | 14 passed, **1 failed**: "the clip page, keyboard only" still opened the inbox at `/` (bug 95) |
| Inbox suite after the fix | **3 passed**; the new redirect test fails without the redirect, as it should |
| Full Playwright suite, run 2 | **16 passed**: the home page (figures equal `nexar-test.json`, a confirmed clip, the Nexar credit, links into the inbox and the evaluation), the old-link redirect, demo walkthrough 16.5 s, 58 equivalence queries, the frame-sync gate (600 of 600, max offset 0 px; playback 0 mismatches) |
| `make demo` from the working copy at `39b5d99`, steps 1 and 3-9 | **passed**, 23.7 s; step 2 skipped and named |
| Home page on the stack's API (live mode) | the clip shown is confirmed; 15.2% and 20.6%; no demo notice, and the Nexar credit under the clip is shown; inbox figures 10, 5, 5, 0 |
| Screenshots | the home page in light and dark at 1440 px and 390 px |

Files: `m5-s18-home-demo-run1.json` (from run 1), `m5-s18-home-demo-run2.json`, `m5-s18-home-makedemo.json`, `sync-gate-s18-home.json`.

**Dashboard pages in the home page's style (section 7.4), 2026-12-20.** The user said the home page
looked right but the dashboard pages still looked generated. Unslop audit, then grouped sections,
segmented controls, status as a glyph and word, a slim demo strip and footage thumbnails. Gate:

| Check | Result |
|---|---|
| Unit tests (vitest) | **104 passed** |
| Full Playwright suite, run 1 | **17 passed**, including a new test that every inbox thumbnail draws a frame and leaves no video open; frame-sync gate 600 of 600, max offset 0 px, playback 0 mismatches |
| Cost seen in that run | the demo walkthrough took 37.0 s (16.5 s before) and the sync gate's playback sampled 273 frames (559 before), probably because the thumbnails load in the background; both still pass |
| `make demo` from the working copy at `3a251bd`, steps 1 and 3-9 | **passed**, 30.6 s; step 2 skipped and named |
| Home page and inbox figures on the stack's API | confirmed clip, 15.2% and 20.6%, no demo notice; 10, 5, 5, 0 |
| Thumbnails on the stack's API, first try | **invalid**: the script counted rows before they loaded ("1 of 0"), bug 96 |
| Thumbnails on the stack's API, rerun on a fresh stack | **10 of 10 drawn** in 14.0 s, no video left open |

Files: `m5-s18-dash-demo-run1.json`, `m5-s18-dash-makedemo.json`, `sync-gate-s18-dash.json`.

**No coloured dots (7.4, amended), 2026-12-20.** Vitest **104 passed**; full Playwright suite
**17 passed** (demo walkthrough 28.9 s, 58 equivalence queries, frame-sync gate 600 of 600, max
offset 0 px, playback 0 mismatches). The change touches only markup in the shell, inbox, clip page
and status label, so `make demo` was not rerun for it. File: `m5-s18-nodots-demo-run1.json`.

**Bug 97 (CI), 2026-12-20.** Without `web/public/demo`, as in CI: 14 passed, 4 skipped, none failed.
With it: **18 passed** (walkthrough 26.4 s, sync 600/600, 58 queries identical). CI at `0d60c9a`: every
job passed.

**Public walkthrough after the merge (`4947be7`), 2026-12-20, with a trace (bug 91's procedure).**
Both runs **failed** at step 9: the evaluation page's label was not there within 5 s.
- Run 1 (`m5-s18-public-run1.json`): steps 1-8 in 16.3, 8.5, 5.3, 7.0, 24.9, 2.9 and 13.9 s.
- Run 2 (`m5-s18-public-run2.json`): steps 1-8 in 5.3, 11.5, 3.9, 10.2, 23.8, 3.5 and 19.8 s.
- In both traces the page's code for the evaluation page (20 KB; 0.3-0.6 s with curl) was asked for
  and had not arrived when the step ended. A probe along the same path: a small fetch took 0.3 s on
  the clip page, then 10.9 s and 5.8 s on the search page; the evaluation label came 16.7 s after the
  click. On the inbox at about 10 Mbit/s, the thumbnails read 0.1-4.9 MB each (21 MB), 7 of 10 drew
  in 45 s and 3 never drew. Bug 98.

**Bug 98, thumbnails read at most 256 KB (7.4, second amendment), 2026-12-20.** Vitest **109 passed**
(5 new for the range read; removing its cancel fails one). Full Playwright suite **19 passed**:
thumbnails 10 drawn from 2,621,440 bytes of video (exactly 256 KB each), and at 10 Mbit/s with 40 ms
latency, 10 drawn in 5.7 s from the same bytes; walkthrough, 58 queries and sync 600/600 as before. The
previous thumbnail code fails both new tests (16 clip requests for 10 rows, one of 8 MB). The data
run for S19 was replaying at the same time, so times are slower than usual.

**Bug 98, live against `make demo` at `b1cc896` (the app as at `ab1388c`), 2026-12-21.** The stack was
built with a Docker config without the credential helper: twice the helper timed out over WSL before
anything was built, and one attempt was stopped by a 15-minute limit of my own mid-build. Clips are
served live through the store's presigned URLs.
- With S19's data run replaying (load 14-28): walkthrough run 1 **failed** at step 3 (the event span
  still hidden after 5 s; `m5-s19-thumbs-makedemo.json`); run 2 **passed** in 106.3 s
  (`-run2.json`). The thumbnail checks: both failed on bug 99 (the test's URL filter) with all 10
  drawn; after the fix the 10 Mbit/s one passed (10 drawn in 14.75 s, 262,144 bytes each) and the
  other failed waiting 5 s for the inbox list itself.
- **Clean, after the data run (load under 3): walkthrough passed in 24.6 s, steps 1 and 3-9**
  (`-run3.json`); `home.spec.ts` **5 of 5** live: 10 thumbnails drawn in 3.7 s, and 10 in 0.7 s at
  10 Mbit/s, each 262,144 bytes, one request per row.

**Public walkthrough after the merge of bug 98 (`8f4ac16`), 2026-12-21, with a trace.** The site
still had S17's 10 clips. The link measured 1.38 MB/s (a 10.6 MB clip in 7.7 s).
- Run 1 (`m5-s19-public-thumbs-run1.json`) **failed** at step 3: the event span was still hidden
  after 5 s. Step 1 took 15.0 s. In the trace, the first thumbnail's 256 KB range request for a clip
  not yet fetched since the deploy got no response in 14.7 s, and the thumbnail gave up. While it
  hung, everything else on the connection to the site waited with it: the next two thumbnails'
  redirects took 12 s, and the clip page's code (9.6 KB) took 25.2 s. The same range request took
  0.8 s with curl a few minutes later.
- Run 2 (`-run2.json`), straight after: **passed** in 51.2 s, all of steps 1 and 3-9, including step
  9 (the evaluation page), where both S18 runs failed.

**The tab icon (`docs/DASHBOARD.md` section 7.5), 2026-12-21.** Vitest **109 passed**. Playwright as
in CI (no demo snapshot, no sync fixture): **13 passed**, 7 skipped, including the new
`icons.spec.ts`. With the 30-clip demo snapshot copied in: **18 passed** (walkthrough, 89 queries over
30 clips identical, thumbnails), 2 skipped for the sync fixture; with the fixture: those 2 and the inbox
tests **4 passed**, frame sync 600 of 600, 0 playback mismatches. An earlier run with the snapshot
linked rather than copied failed 4 demo tests: the build does not copy a linked folder, so the app had
no clips (a test setup error, not the change). The stock icon fails the new test on its hash.

**The tab icon, a bolder mark (7.5, amended), 2026-12-21.** The wave "W" was looked at on light and dark
tab bars at 16 and 32 px and in the top bar of both themes before the PR (a first draft filled only
the middle 40% of the box and was enlarged). Vitest **109 passed**. Playwright as in CI: **13
passed**, 7 skipped. With the 30-clip demo snapshot and the sync fixture copied in: **20 passed**
(walkthrough, 89 queries identical, thumbnails, frame sync 600 of 600, 0 playback mismatches).

**Bug 103, a tab opened before a deploy (7.6), 2026-12-21.** Vitest **118 passed** (9 new: the error
wordings, the once-only reload, the rewrite pattern). Playwright as in CI: **15 passed**, 7 skipped,
including both cases of the new `stale-tab.spec.ts` (the next page's code file answering 404, and
answering `index.html`). With the handler removed and the app rebuilt, both cases **fail** with the
URL still `/`, the reported symptom. With the 30-clip demo snapshot and the sync fixture: **22
passed** (89 queries identical, frame sync 600 of 600, 0 playback mismatches).

**Bug 103 on the public site, after the merge (`e21533d`).** The deployed code holds the reload
(`wn-reload` in its main file). But an old code file, and file names that never existed, still got
`index.html` (200, `text/html`): Vercel did not apply the rewrite's lookahead. The rewrite now lists
the page routes (7.6, amended). Vitest **119 passed**.

**Bug 103, after the second merge (`a68615f`).** Made-up paths still answered `index.html`; the
fallback is Vercel's Angular preset. `"framework": null` (7.6, amended again). Vitest **120 passed**.

**Bug 103, after the third merge (`4a32030`).** Every path still answers `index.html`, made-up ones
included; the 404 for missing files is not achieved and stays open. Against the public site:
`stale-tab.spec.ts` **2 of 2 passed** (a link whose page code answers 404, or `index.html`, opens the
page by a full load), and the public walkthrough **passed** in 26.3 s, steps 1 and 3-9, with a trace
(`m5-s19-public-bug103-run1.json`).

**Scroll effects on the home page (7.7), 2026-12-21.** Frames at 8 scroll positions were looked at in
light and dark: the video enters at 90% and grows to full size, the opening fades as it leaves the
top, the three cards rise in one after another. Vitest **120 passed**. Playwright as in CI: **18
passed**, 7 skipped, including the new `scroll.spec.ts` (every marked element follows a view timeline,
a card below the fold reaches full opacity in view, none animate with reduced motion, the dashboard
pages have none). With the 30-clip demo snapshot and the sync fixture: **25 passed** (89 queries
identical, frame sync 600 of 600, 0 playback mismatches).

### S19: a demo of 30 clips (2026-12-21)

Data run `demo-s19-run1` (`docs/RELEASE.md` section 10): 30 clips, 21 confirmed, 9 rejected, the first
10 being S17's 10. All on the thumbnails fix (bug 98).
- **Live, the data run's API (30 rows):** thumbnails 30 of 30 drawn in 9.4 s, 7.9 s at 10 Mbit/s,
  7,864,320 bytes. Walkthrough steps 1-9 **passed** in 32.8 s: `m5-s19-demo30-live-run1.json`.
- **Demo mode, the new snapshot bundled:** full suite **19 passed**. Walkthrough 26.3 s
  (`m5-s19-demo30-demo-run1.json`), snapshot equivalence 89 queries over 30 clips identical,
  thumbnails 30 in 8.2 s and 9.7 s at 10 Mbit/s, frame sync 600 of 600, 0 playback mismatches.
- **`make demo` from a fresh clone** at `c21881d` (dataset commit `b400cef`, 30 clips): walkthrough
  **passed** in 55.7 s, steps 1 and 3-9: `m5-s19-makedemo-fresh-run1.json`.
- **Public, after the merges and Neon's rows replaced (30 clips):** 89 of 89 saved searches identical
  through the public link; walkthrough run 1 **passed** in 52.1 s, steps 1 and 3-9, with a trace:
  `m5-s19-public-30-run1.json`. `scroll.spec.ts` against the public site: **3 of 3 passed**.

# S12 results: the dashboard's sync gate

Gate (`docs/DASHBOARD.md` section 5): the player draws the verifier's boxes in sync with the video,
frame by frame, checked from Playwright screenshots. Test: `web/e2e/sync.spec.ts`. Fixture:
`eval/winnow_eval/sync_fixture.py`, a synthetic drive through the real edge path (replay with blur, a
button clip, a 30 fps replay of the blurred clip). Headless Chromium 1255 (Playwright 1.65.2),
1920×1200 viewport, device scale 1.

**Result: passed (run 6, on the final player).**

| Check | Run 6 |
|---|---|
| Frames stepped with `.` | 600 of 600 |
| Barcode read, frame index and sample all agree | 600 of 600 |
| Overlay box offset from the true box, max | 0 px |
| Playback at 1×: callbacks | 145 |
| Playback: sample drawn ≠ frame at `mediaTime` | 0 |
| Playback: barcode earlier than `mediaTime` | 0 |
| Playback: barcode later (capture lag, reported) | 10, max 2 frames |
| Frames the browser skipped at 1× (counted, not failed) | 455 |

The browser skipped most frames at 1×, probably because headless Chromium decodes in software and the gate copies
every presented frame back to read its barcode. A skipped frame is never drawn, so the gate cannot
fail on it.

## Every run

| Run | Result | What it found | Files |
|---|---|---|---|
| 1 | hung, no report | stepping could not reach frame 599, and the 1:1 stage was clipped; the gate had no per-frame timeout (bug 65) | none |
| 2 | failed | stepping passed (600/600, 0 px). Playback 7 of 85 "mismatches", all from the check's own capture delay (bug 67) | `sync-gate-run2-summary.json` |
| 3 | failed | stepping passed. Playback barcodes unreadable: two copies caught two frames (bug 68) | `sync-gate-run3-summary.json` |
| 4 | passed | 600/600, 0 px; 262 callbacks, 0 mismatches. Its full report was overwritten before it was copied (bug 70); the summary line is kept | `sync-gate-run4-summary.json` |
| 5 | passed | rerun after the first fix for bug 69 changed the player: 600/600, 0 px; 327 callbacks, 0 mismatches | `sync-gate-run5.json` |
| 6 | **passed** | rerun after the final fix for bug 69: the recorded result | `sync-gate-run6.json` |

Each change to the gate, and why, was written into `docs/DASHBOARD.md` section 5 before the next run.

## Other tests

- **Inbox e2e:** `web/e2e/inbox.spec.ts`. Covers the mocked API, a streamed alert inserted and announced, URL filters, the theme following the system and a remembered manual choice, and the clip page by keyboard only. 3 tests, 30 of 30 passes with `--repeat-each 10`.
- **Screenshots:** light and dark, of synthetic data only, in `web/e2e/screens/`.
- **Unit tests:** 68 (vitest). They cover sample selection, the step clamp for both duration conventions, geometry, detections parsing, token contrast and formats.

## Real clip, visual check (not committed)

One clip from S11's M4 run 3 was opened in light and dark mode: the clip the verifier confirmed with score 0.598 (Nexar footage, kept off the repo). The YOLO11m replay was rerun locally and reproduced the recorded score exactly. The boxes drawn match the detections file at the displayed scale.

One finding for the verifier, not the dashboard: at 12.0 s YOLO11m reports a 0.65 "car" covering most of the night frame. It looks like glare. Its track (24) raised the `closing_fast` event that confirmed the clip, so this verdict may be a false confirm. It is a candidate hard example for the next feedback iteration.
