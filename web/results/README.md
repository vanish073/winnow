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
