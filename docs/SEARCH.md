# S13: search, map, incident reports, eval charts, demo mode

Status: spec, written before the code and before the M5 run (2026-12-09).

S13 adds the rest of the fleet manager's dashboard (BRIEF: "map, search by vehicle type, event,
place, time of day"; pipeline step 10). It also adds demo mode (PLAN D14).

Gate **M5**: the 2-minute demo script (section 7) runs start to finish.

## 1. Where and when a clip was recorded

A replay has no GPS and no wall clock, so both come in as inputs.

**Edge inputs (`winnow_edge replay`):**
- `--gps <csv>`: a position log with header `t,lat,lon`.
  - `t` is media time in seconds; `lat` and `lon` are WGS 84 degrees.
  - Rows are sorted by `t`. A row that isn't sorted is an error.
- `--gps-illustrative`: marks the log's positions as illustrative, not measured (see "Illustrative positions").
- `--start-time <RFC 3339 with offset>`: the wall-clock time of media time 0, for example
  `2026-11-20T08:15:00+05:30`.

**Clip meta:** each clip gets three optional fields. Meta stays version 1, because the fields are additive and older parsers ignore them.
- `"recorded_at"`: start time plus the clip's start, RFC 3339 with the same offset.
- `"location": {"lat": .., "lon": ..}`: the position at the clip's first trigger, or its midpoint if it has none.
  - It is interpolated linearly between the two fixes around that time.
  - There is no location if the time is outside the log or the two fixes are more than 5 s apart. Positions are never extrapolated.
- `"location_source": "gps" | "illustrative"`.

**Illustrative positions.** The Nexar demo clips have no GPS: their metadata is only event times, light, weather and scene.
- The demo drive is given a made-up route, `eval/winnow_eval/demo_route.py`, a polyline in Bengaluru driven at 30 km/h.
- It runs with `--gps-illustrative`. The label is stored with the clip.
- Wherever a position is shown, the map and the clip page say the positions are illustrative and why.
- An illustrative position is never shown without that label.

## 2. Ingest

**Migration `004_search.sql`, new `clips` columns:**

| Column | Type | Source |
|---|---|---|
| `recorded_at` | timestamptz | meta `recorded_at`; NULL if absent |
| `recorded_offset_min` | smallint | the UTC offset `recorded_at` was written in. Postgres keeps the instant, not the offset, and the API returns the time in its own offset |
| `local_hour` | smallint (0-23) | hour of `recorded_at` in its own offset |
| `location` | geography(Point, 4326) | meta `location`; NULL if absent |
| `location_illustrative` | boolean | `location_source == "illustrative"` |

There is a GiST index on `location`. Vehicle classes and event types come from the existing
`track_summaries` and `events` tables.

**`GET /v1/search`:**

Parameters:

| Parameter | Values |
|---|---|
| `event` | one or more event types |
| `class` | one or more vehicle classes |
| `tod` | `night`, `morning`, `afternoon`, `evening` |
| `status` | `confirmed`, `rejected`, `pending`, `failed` |
| `vehicle` | vehicle id |
| `bbox` | `w,s,e,n` |
| `before`, `limit` | keyset paging, as `/v1/clips` |

Several values of one parameter are joined with commas.

How filters combine:
- Values of one facet are ORed, and facets are ANDed.
- A clip matches `class=car` if any of its tracks is a car.
- A clip matches `event=cut_in` if any of its events is a cut-in.
- Time of day is the clip's local hour, in these fixed buckets:

  | Bucket | Hours |
  |---|---|
  | night | 21:00-05:00 |
  | morning | 05:00-12:00 |
  | afternoon | 12:00-17:00 |
  | evening | 17:00-21:00 |

  A clip with no `recorded_at` matches no `tod` value.

The response is `{clips, next, facets, points}`:
- `clips`: the `/v1/clips` summaries plus `lat`, `lon`, `location_illustrative` and `recorded_at`.
- `facets`: for each facet, the count per value under every other filter but not its own (disjunctive faceting), so ticking a value never makes its siblings' counts disappear.
- `points`: `{id, lat, lon, status, illustrative}` for all matches with a location, up to 2000, for the map. The `bbox` filter doesn't apply to `points`, so the map can show what is outside the current view.

## 3. Incident reports

`GET /v1/clips/{id}/report` returns `{sentences: [{text, source}], markdown}`.

**Template rules ("only state what tracks show"):**
- Each sentence comes from one row: the clip, an event, a track summary, the verification, or an alert. `source` names that row.
- Every number in a sentence is formatted from that row.
- No sentence infers anything the rows don't hold: no speeds, distances, fault, injury or "collision". Events are named by their type ("closing fast", "cut-in", "pedestrian in path"), with the class and track the edge recorded.

**Tests:**
- every number in the text is found in the source row;
- a list of banned words (`collision`, `crash`, `accident`, `fault`, `injur`, `speeding`, `km/h`, `mph`) never appears;
- reports for clips with no events, no verification or no location are still correct.

The dashboard shows the report on the clip page, with copy and print.

## 4. Eval charts page

`/eval` shows the headline chart: recall of safety events against the share of bytes uploaded, with confidence bands and the baselines on the same axes (BRIEF "Evaluation").
- **Source:** the committed `eval/results/nexar-tune.json` and `nexar-test.json`. A script, `eval/winnow_eval/web_eval_data.py`, writes them to `web/public/eval/` (numbers only).
- **Labels:** each chart names its dataset, split, commit and date. S14 replaces the numbers; the page reads whatever files are there.
- **Drawing:** SVG drawn by the app, no chart library. Colours come from the design tokens, in light and dark, and every chart has a table equivalent for screen readers.

## 5. Map

The map is MapLibre GL JS, loaded only on the search page.
- **Tiles:** OpenFreeMap, which is free and needs no key, with OpenStreetMap attribution. The style URL is configuration.
- **Points:** coloured by status; a click opens the clip. With "Search this area" the map sets `bbox`.
- **Illustrative label:** if any point shown is illustrative, a note on the map says so.
- **Tests:** no external network. Tiles and style are routed to a local blank style.

## 6. Demo mode (D14)

**The snapshot is a real pipeline run's output, exported:**
- `winnowctl export-snapshot --out <dir> [--limit N]` writes the SnapshotSource layout from S12: `clips.json`, `clips/<id>.json`, `.mp4`, `.dets.jsonl`, and now `clips/<id>.report.json`.
- It also writes a search index, `search.json`: every clip's facet values and position.

Nothing in the snapshot is hand-made.

**Search in the snapshot:**
- The snapshot's search runs in the browser. It uses one TypeScript function with the same semantics as section 2, including the facet counts.
- **Equivalence test:** for a fixed grid of queries over the exported data, the browser search and the API search return the same ids in the same order, and the same facet counts.

**Activation:**
- At start, the app calls `GET /healthz` with a 3 s timeout. If the API can't be reached and a bundled snapshot exists, it switches to demo mode. `?demo=1` forces it.
- In demo mode a banner stays on every page. It says:
  - the data is a recorded snapshot, because the live service is not reachable;
  - the clips are © Nexar, used under the Nexar Open Data License;
  - the positions are illustrative.

**Clips:** Nexar clips from the **train** split, never the frozen test split, with faces and plates blurred by the edge.
- The snapshot files live outside git: they are built into `web/public/demo/`, which is gitignored, by `make demo-snapshot`.
- Hosting them for the deployed build is S15's job, as part of the dataset release.

## 7. M5: the 2-minute demo script

**Data run** (`eval/winnow_eval/demo_run.py`, before the walkthrough):
1. A fresh local stack (Postgres + S3), the ingest service and the verifier start.
2. The demo drive is built: Nexar train clips joined by `make_drive --kind mixed`. Positives are chosen by id order, with no look at results. The drive is about 8 minutes long.
3. `winnow_edge replay` drives it at 1× speed with the following, and uploads its clips:
   - blur;
   - the illustrative route (`--gps-illustrative`);
   - `--start-time 2026-11-20T08:15:00+05:30`.
4. The verifier runs as a batch over the uploaded clips, as deployed (D13).
5. `winnowctl export-snapshot` writes the demo snapshot.

**The walkthrough** (`web/e2e/demo.spec.ts`; each step asserts what it shows):

| # | Step | Assertion |
|---|---|---|
| 1 | Open the inbox | at least one confirmed clip; status badges shown |
| 2 | A driver report arrives live (live stack only). The data run holds back one button clip, cut and blurred by the edge but not sent, and it is uploaded during the walkthrough. A button clip gets its driver alert on upload; verifying one takes about 2 min on this laptop, too long for the script. | the row appears marked New, and is announced |
| 3 | Open the confirmed clip | video plays; overlay draws; event span on the timeline |
| 4 | Step to the event's peak frame | overlay shows the event's track |
| 5 | Read the incident report | it names the event type, class and verdict, and passes the section-3 rules |
| 6 | Search: event type + vehicle class + time of day | the clip is in the results; facet counts shown |
| 7 | The map | the clip's point is shown; the illustrative note is visible |
| 8 | "Search this area" | the results are restricted to the box and still contain the clip |
| 9 | Eval page | the chart and its table render with the dataset label |

**Pass conditions:**
- the walkthrough runs start to finish, in at most **120 s** of browser time, against the live stack (steps 1-9) and against demo mode (steps 1 and 3-9);
- the snapshot equivalence test (section 6) passes;
- every illustrative position on screen carries its label.

The walkthrough's pauses are part of the script; it is not run faster to fit the time. A failure is recorded in `docs/BUGS.md`, fixed, and the gate is run again, with any change to the gate written here first.

## 8. Other tests

- **Edge:** GPS interpolation and refusal (gaps over 5 s, out of range, unsorted), `recorded_at` arithmetic across midnight and offsets, and meta fields absent when the inputs are absent.
- **Go against the stack:** search filters, the facet counts (checked against a brute-force count in Go over the same rows), `bbox`, paging, reports, and the export.
- **Web unit tests:** facet logic (the same cases as Go), tod buckets, report rendering and the chart's scales.
