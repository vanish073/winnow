# S15: release (protocol)

Written on 2026-12-12, before any S15 code. A change after work starts is written here, with its
reason, before it is used.

PLAN S15: deploy (D13), README with the curve and a reproduce command, the dataset release, a demo
video. Gate: **a fresh clone runs `make demo` successfully, and the public link works.**

## 1. Decisions (user, 2026-12-12)

- **Deploy: Render + Neon, no clip store.** Cloudflare R2 now needs a payment method on file even
  for free use, so the planned clip store is dropped. The Go service runs on Render (free web
  service), Postgres + PostGIS on Neon (free), and the dashboard on Vercel (Hobby). The clip videos
  and the verifier's detections are static files served with the dashboard. **Uploads do not work on
  the deployed service**; the full pipeline, uploads included, runs locally with `make demo`.
- **Release: a public Hugging Face dataset** under the user's account. `make demo` downloads the demo
  snapshot from it at a pinned revision and checks its hashes.
- **Repo:** stays private. S15 prepares it for publication (README, history scan); the user decides
  at the end of the shift.
- **Demo video:** recorded by Playwright from the M5 walkthrough in demo mode, with captions, no voice.

Free-tier terms rechecked on 2026-12-12 (D13): Render free sleeps after 15 min idle and wakes in about
a minute, 750 instance hours a month per workspace; Neon free has 1 GB storage per project and 100
compute hours a month; R2 needs a payment method; Vercel Hobby is non-commercial only.

## 2. The deployed shape

```
browser ── https://<project>.vercel.app ── static dashboard + /demo/ (the snapshot: clips, detections)
                   │  rewrites /v1/* and /healthz
                   ▼
            Render: ingest (read-only) ── Neon: Postgres + PostGIS
```

- **One origin.** The dashboard already calls `/v1` and `/healthz` on its own origin. Vercel rewrites
  those paths to the Render service, so the browser never makes a cross-origin call.
- **Objects without S3.** With `WINNOW_DATABASE_URL` set and no S3 endpoint but
  `WINNOW_OBJECT_BASE_URL` set (e.g. `/demo/`), the service runs **read-only**: the clip video and
  detections routes redirect to `<base><object key>`, and the upload routes answer 503 with a reason.
  The keys are the snapshot's layout (`clips/<id>.mp4`, `clips/<id>.dets.jsonl`), so the redirect lands
  on the same files the dashboard's demo mode reads.
- **Cold start.** When the API is asleep, `/healthz` misses the dashboard's 3 s timeout and the dashboard
  opens in demo mode with its banner (D14). The same data either way, since both come from one snapshot.

## 3. Loading a snapshot into a database: `winnowctl import-snapshot`

Neon and `make demo` both start empty. Both are filled from the M5 data run 4 snapshot (the one the
dashboard bundles) by one command: rows into Postgres, and, when an S3 store is configured, the clip
and detection files into it under the keys above.

**Check (written before the code):** import the snapshot into an empty schema, export it again with
`export-snapshot`, and compare. Every JSON file must be equal after parsing, and every `.mp4` and
`.dets.jsonl` byte-identical. A field that cannot round-trip is a failure, not a tolerance.

## 4. `make demo`

From a fresh clone, with Docker, make, curl and sha256sum only:
1. Download the snapshot from the Hugging Face dataset at the pinned revision; check every file against
   the hash list committed in the repo.
2. Build and start Postgres + PostGIS, SeaweedFS, the ingest service and the dashboard (a static build
   served by a small container), all in Docker.
3. Run `import-snapshot` into it.
4. Print the URL. `make demo-down` stops it and keeps nothing.

**Gate check:** clone the repo into a new directory, run `make demo` there, and pass the M5 walkthrough
in live mode against it, except the steps that need a vehicle uploading during the walkthrough. Those
steps are named in the result, not silently dropped.

## 5. The Hugging Face dataset

Contents, all under the licences of their sources:
- `splits/nexar.csv` (clip ids and split) and the event windows used by the scorer, derived from
  Nexar's annotations: **Nexar Open Data License, with attribution**.
- The synthetic-drive construction (SPEC 11): seed, rates, and each drive's clip order, for both splits.
- The results: every curve's JSON (`eval/results/*.json`) and the figures.
- `demo/`: the M5 run-4 snapshot (from S17: the S17 data run's; from S19: the S19 data run's). 30 Nexar `tune` clips (6 until S17, 10 until S19) blurred by the edge, the verifier's detections,
  and the exported metadata. No IDD, no DoTA, no `test` clip.
- A card: what it is, how it was made, the licences, and what it must not be used for (the Nexar
  licence's restrictions).

Not in it: any raw Nexar video beyond the 30 blurred demo clips (6 until S17, 10 until S19; sections 9 and 10), IDD anything, model weights.

## 6. README, video, publication

- **README:** what Winnow is, the curve (Nexar test) with the baselines, the headline numbers from
  `docs/EVALUATION.md` section 7 with their limits, the architecture, the public link, `make demo`,
  and how to reproduce each result.
- **Video:** the M5 walkthrough in demo mode, recorded at 1280×720 by Playwright, with captions naming
  each step. Committed only as a link (it contains Nexar clips, which stay in the dataset).
- **Before publication:** scan the full history for secrets and for data that must not be public (IDD
  images, Nexar video, personal data). Findings are reported to the user; nothing is rewritten without
  their decision.

## 7. Carried from S14

The dashboard's evaluation page gains the synthetic continuous drives, each labelled **synthetic** on
the page, with the false-alarm table.

## 8. Hourly health check (S16)

PLAN section 3 promised an hourly CI check that opens an issue if the API is down; S15 shipped without
it. `.github/workflows/health.yml` runs `tools/health/check.sh https://winnow-kohl.vercel.app` at 17
minutes past every hour (and on demand). Through the public origin it checks that the dashboard page
is served, that `/healthz` answers `{"status":"ok"}` (the API on Render is up), and that `/v1/clips`
lists at least one clip (the API reaches Neon). The API sleeps when idle and takes about a minute to
wake, so each check gets 3 attempts of up to 90 s, 20 s apart. On a failure the workflow opens an
issue labelled `health`, or comments on the one already open, and the run fails; when the checks pass
again it closes the issue.

- **Tested:** `eval/tests/test_health_check.py` runs the script against fake deployments: healthy
  (passes), API unreachable behind the proxy (502), a page served where the API should be, an empty
  database, and nothing listening. Each fails exactly the checks it breaks. Against the live site it
  passed all three checks.
- **Cost:** each check wakes the API for about 16 min (Render spins a free service down after 15 min
  idle), about 200 h a month of the 750 free instance hours, and the database for about 5 min (Neon
  scales to zero after 5 min), about 15 of the 100 free CU-hours a month at 0.25 CU. Both as of
  2026-12-17.
- **Limit:** GitHub disables scheduled workflows in a public repository after 60 days with no
  activity in it; re-enable it from the Actions tab.

## 9. S17: a demo of 10 clips (written before any run)

**Decision (user, 2026-12-17):** the public dashboard shows 10 clips, not 6. The clips are still
Nexar `tune` clips blurred by the edge, under the Nexar licence with attribution; no `test` clip, no
IDD, no DoTA. Section 5's "the 6 blurred demo clips" becomes "the 10".

The number of clips is what the edge cuts from the demo drive (SEARCH.md section 7); it is not picked
by hand. Run 4's 30-minute drive gave 6. Runs 3 and 4 gave identical clips (`--speed 0` drops no
frame), and `make_drive` adds clips in a fixed order, so a longer drive starts with the same clips.
The length is chosen from that, once, before the data run:

1. **Sizing replay.** A 60-minute mixed `tune` drive (`make_drive`, the same arguments as the data
   run), replayed by `winnow_edge replay --speed 0` with the data run's flags (models, `--detect-fps
   5`, blur, clips) but no upload. If it cuts fewer than 10 clips, it is repeated at 90 minutes.
2. **The length** (amended after the sizing replay, before the data run; bug 89). The drive ends at
   the whole second nearest the midpoint between the 10th clip's end and the 11th trigger, both read
   from the sizing log, and is cut there exactly (`make_drive --exact`: the last Nexar clip is cut,
   stream copy, and its event dropped from the drive's JSON if the cut falls before the event ends).
   The first rule, `ceil((end of the 10th clip + 60 s) / 60)` minutes of whole Nexar clips, could not
   give 10: the 10th and 11th triggers (2929.2 s and 2962.2 s) are in the same Nexar clip (00245,
   2929.0-2969.2 s), so whole clips give 9 or 11. Sizing replay (60 minutes, 97 Nexar clips): 13
   clips; the first 6 identical to run 4's (start, end and trigger times); the 10th ends at 2935.0 s.
   The drive is therefore 2949 s.
3. **The data run** (`demo_run --minutes <that>`), unchanged otherwise. **Checks:** exactly 10
   clips uploaded; the first 6 are run 4's 6 (same Nexar sources and cut times, from the replay log);
   at least one confirmed clip; every position labelled illustrative. A different count is not trimmed
   or padded: it is recorded in `docs/BUGS.md`, the length rule is fixed here, and the run repeated.
4. **The gate, as in S13 and S15:** the walkthrough in demo mode and live against the data run
   (SEARCH.md section 7's pass conditions), and the snapshot equivalence test. Added after the live run (bug 90):
   every walkthrough kept as a result writes its report with `WINNOW_M5_OUT` to a path outside
   `test-results/`, which the next Playwright run empties.
5. **Release:** the dataset rebuilt by `release.py` with the new snapshot and a re-recorded video
   (it shows the inbox), uploaded as a new dataset commit; downloaded again into an empty folder,
   every file must match its `SHA256SUMS`. `data/demo/SOURCE` and `SHA256SUMS` then pin that
   commit. Older dataset commits stay as they are.
6. **A fresh clone runs `make demo`** from the new pin and the walkthrough passes against it.
7. **Deployment.** First, before the merge: the new snapshot imported into a scratch schema on Neon
   and checked against its `search-check.json` (so the replacement is known to work). After Vercel
   has built from the merge (it then serves the new clip files), Neon's rows are replaced: the tables
   emptied, then `import-snapshot`. Between the two, the API can list a clip whose file the site no
   longer serves, for a minute or two. Then: 10 clips through the public link, every saved search check
   answered identically, a clip downloaded through the site hashes to its id, uploads 503, and the
   hourly health check passes.

## 10. S19: a demo of 30 clips (written before any run)

**Decision (user, 2026-12-20):** the public dashboard shows 30 clips, not 10. Still Nexar `tune`
clips blurred by the edge, under the Nexar licence with attribution; no `test` clip, no IDD (its
licence forbids distributing its frames, even blurred), no DoTA. Indian footage waits for the
user's own recordings. Section 5's "the 10 blurred demo clips" becomes "the 30".

Section 9's method, unchanged except for the numbers:

1. **Sizing replay.** A 180-minute mixed `tune` drive (`make_drive --split tune --kind mixed
   --minutes 180`), replayed by `winnow_edge replay --speed 0` with the data run's flags (models,
   `--detect-fps 5`, blur, clips), no upload. S17's sizing gave 13 clips in 60 minutes, so 180 should
   give about 39. If it cuts fewer than 31 clips, it is repeated at 240 minutes.
2. **The length:** the drive ends at the whole second nearest the midpoint between the 30th clip's
   end and the 31st trigger, both read from the sizing log, and is cut there exactly (`make_drive
   --exact`, section 9's rule after bug 89).
3. **The data run** (`demo_run --minutes <that> --exact`). **Checks:** exactly 30 clips uploaded; the
   first 10 are S17's 10 (same Nexar sources and cut times, from the replay log); at least one
   confirmed clip; every position labelled illustrative. A different count is not trimmed or padded:
   it is recorded in `docs/BUGS.md`, the rule fixed here, and the run repeated.
4. **The gate, as in S17:** the walkthrough in demo mode and live against the data run, the snapshot
   equivalence test, and the inbox thumbnails (section 7.4 of `docs/DASHBOARD.md`): every row's frame
   drawn, live, with 30 rows. Every walkthrough kept as a result is written with `WINNOW_M5_OUT`
   outside `test-results/`.
5. **Release** as section 9 step 5: the dataset rebuilt with the new snapshot and a re-recorded
   video, uploaded as a new commit (one file at a time, with retries: large uploads stall), downloaded
   again into an empty folder, every file matching `SHA256SUMS`; `data/demo/SOURCE` and `SHA256SUMS`
   pin that commit.
6. **A fresh clone runs `make demo`** from the new pin and the walkthrough passes against it.
7. **Deployment** as section 9 step 7, with 30 clips: a scratch schema on Neon first, then after the
   merge and Vercel's build, Neon's rows replaced; then 30 clips through the public link, every saved
   search check identical, a clip downloaded through the site hashing to its id, uploads 503, the
   health check passing, and the public walkthrough recorded (every run kept).

**Size.** About 300 MB of video per Vercel deployment (S17: about 100 MB). Vercel's limits page
(read 2026-12-20) gives no cap on build output for git deployments, 64 GB of build disk and 100 GB a
month of transfer on the free plan; a reported 10 GB cap on stored deployments is not on that page
and is not confirmed. The README's "10 blurred Nexar clips" and similar counts are updated with the
release.

## Results

**Snapshot round trip (section 3), 2026-12-12.** `TestImportThenExportReproducesTheSnapshot` builds a
snapshot through the real upload and verify path (8 clips: places and offsets, a driver report,
confirmed and rejected verdicts, with and without detections, pending clips), then imports and
exports it: identical. Three deliberate faults in the importer (local hour off by one, alert times
taken from the clip, failed and pending jobs swapped) each made it fail. On the M5 run-4 snapshot
itself (imported into a scratch schema and bucket, exported, compared): **27 of 27 files equal**.

**Read-only mode**, in the `winnow-ingest` image (41.6 MB, distroless) against a scratch schema:
health ok; list, detail, search and report served from Postgres alone; the video and detection routes
redirect to `/demo/clips/<id>.mp4` and `.dets.jsonl`; uploads answer 503 with the reason.

**`make demo` from the working copy (section 4), 2026-12-12**, with the snapshot from a local folder
(the dataset was not yet published): the stack started and loaded the 6 clips; a presigned video
from `127.0.0.1:8334` was byte-identical to its id. The M5 walkthrough against
`http://127.0.0.1:8090`, live: **pass**, steps 1 and 3-9 in 24.4 s; step 2 skipped and named (it
needs a vehicle uploading during the walkthrough). This is not yet the gate: that needs a fresh
clone downloading from the published dataset.

**The gate (section 4), 2026-12-17.** A fresh clone of `s15-release` at `7acbaa3`, `make demo` with no
local source: the snapshot downloaded from the dataset at the pinned commit (27 of 27 files, all hashes
matching), the stack started and loaded the 6 clips. The M5 walkthrough against it, live: **pass**,
steps 1 and 3-9 in 16.6 s; step 2 skipped and named (no vehicle uploading). With the public link
below, **the S15 gate is met.**

**Dataset (section 5), 2026-12-17.** Published at `vmreality/winnow-benchmark`, commit
`6ea71ee91ca2f7f5de93541c7e85cc0161c19da2`, which `data/demo/SOURCE` pins. The first upload was
refused for the card's licence link (bug 86). The published dataset, downloaded at that commit into an
empty folder: **61 of 61 files match `SHA256SUMS`**, none missing or extra. `tools/demo/fetch.sh`
from the dataset into an empty folder: 27 of 27 demo files fetched and matching.

**Deployment (section 2), 2026-12-17.**
- Neon (PostgreSQL 18.7, PostGIS 3.6.4), empty; the snapshot rows loaded with `winnowctl
  import-snapshot` from the `winnow-ingest` image (6 clips, rows only). Against Neon, the image in
  read-only mode answered all **42 of 42** saved search checks (`search-check.json`: ids and facets)
  identically.
- Render, `https://winnow-ingest.onrender.com`: health ok, 6 clips, 42 of 42 search checks, the
  video route redirects to the relative `/demo/clips/<id>.mp4`, uploads 503.
- Vercel, **`https://winnow-kohl.vercel.app`** (built from this branch): the page, the API rewrites
  and the demo files are served; a clip downloaded through the site hashes to its id; 42 of 42 search
  checks through Vercel. The M5 walkthrough against the public link, live: **pass**, steps 1 and 3-9
  in 19.5 s, step 2 skipped and named. With the API refused in the browser, the site fell back to demo
  mode (banner with the Nexar attribution) in 0.9 s.

**History scan before publication (section 6), 2026-12-17.** All 95 commits on all branches, every
version of every file. Reported to the user; nothing rewritten.
- **Secrets:** none. No cloud, Hugging Face, GitHub or API keys, no private keys, no Neon host or
  credentials. The only password is the local development database's (`winnow-dev`), which exists
  only inside the Docker stacks on 127.0.0.1.
- **Data:** no IDD, KITTI, DoTA or Nexar images or video in any commit. The media ever committed are
  the 12 result figures, 4 dashboard screenshots of synthetic data, and a 2 s FFmpeg test pattern
  (`edge/tests/data/tiny.mp4`). Splits hold clip or sequence ids only. The two models are the
  fine-tuned YOLO11n (an IDD-derived model, shared non-commercially with the citation, as the IDD
  licence allows: `edge/models/MODEL_CARD.md`) and YuNet (its licence alongside).
- **Places:** the only coordinates are the made-up demo route in east Bengaluru
  (`eval/winnow_eval/demo_route.py`) and a test that uses one of its points. Labelled illustrative.
- **Personal data:** 85 commits carry the author's personal email address as author and committer;
  the 10 merge commits made on GitHub use the GitHub no-reply address. Public history would show it.
  The user decides whether to keep it, or to rewrite it before the repository is made public.
- **Assistant mentions:** none in any file version or commit message.

**Video (section 6), 2026-12-17.** The demo walkthrough recorded by `web/e2e/demo.spec.ts` with
`WINNOW_RECORD` (1280x720, a caption per step, real map tiles), 36.8 s, converted to H.264. Added to
the dataset as `video/walkthrough.mp4` through the release build (`--video`), at dataset commit
`310ed634a05644af0d2864ce876bfa54357c6b42`: downloaded again, 62 of 62 files match. Only the card,
`SHA256SUMS` and the video changed, so `make demo` stays pinned to `6ea71ee`. The README links it.

**S17, a demo of 10 clips (section 9), 2026-12-17.**
- **Sizing replay:** 60-minute drive (97 Nexar `tune` clips), 13 clips; the first 6 identical to run 4's.
  The 10th clip ends at 2935.0 s and the 11th trigger is at 2962.2 s, in the same Nexar clip, so the
  first length rule could not give 10 (bug 89): the drive is cut at 2949 s.
- **Data run:** 80 Nexar clips, exactly 2949 s; **10 clips** uploaded, 5 confirmed, 5 rejected, 10 of 10
  positions labelled illustrative. The first 6 are run 4's: the same videos (ids), detections, tracks,
  verdicts and positions; only times and alert ids differ (`web/results/README.md`).
- **Gate:** live walkthrough steps 1-9 passed (20.6 s; partial record, bug 90); demo mode passed
  (23.9 s); snapshot equivalence 58 of 58.
- **Dataset:** commit `defe7ab1e3adf082f67c958b6c4013a745621e95` (4 new clips, the re-recorded 39 s
  video, then the snapshot, card and `SHA256SUMS`). Downloaded into an empty folder: **78 of 78
  files match**, none missing; the only other file is the Hub's own `.gitattributes`. `fetch.sh` at
  the new pin: 43 of 43 demo files fetched and matching. Older dataset commits are unchanged.
- **Neon, scratch schema (before the merge):** the snapshot imported (10 clips), the image in
  read-only mode against it answered **58 of 58** saved checks identically; the schema dropped.
- **Fresh clone, `make demo`:** a clone of `s17-demo-10` at `e5aed4c` downloaded the snapshot (all
  hashes matching), loaded 10 clips and reported version `e5aed4c` in 3 min 36 s. The walkthrough
  against it, live: **pass**, steps 1 and 3-9 in 17.5 s, step 2 skipped and named
  (`web/results/m5-s17-makedemo.json`, written with `WINNOW_M5_OUT`).
- **Deployment, after the merge (`a202aee`), 2026-12-18 (UTC):** Vercel served the new snapshot (a new
  clip 200, `clips.json` 10 clips) while the API still listed 6; then Neon's rows were replaced (every
  table but `edge_configs` emptied, then `import-snapshot`: 10 clips). Through the public link:
  `/healthz` ok with version `a202aee`, **10 clips, 58 of 58** saved search checks identical, a clip
  downloaded through the video route hashes to its id, uploads 503.
- **The M5 walkthrough against the public link (live, step 2 skipped and named), three runs, all
  recorded** (bug 91):
  - run 1, minutes after the deploy: **failed** the 120 s limit at 121.8 s, step 1 taking 103.2 s
    (every other step normal) (`web/results/m5-s17-public-run1.json`);
  - run 2: **failed** at step 3: the clip's event span was still hidden after 5 s (`-run2.json`);
  - run 3: **passed**, steps 1 and 3-9 in 20.4 s (`-run3.json`).
  Between runs 2 and 3, the page loaded in under 1 s and a clip (10.6 MB) through the video route in
  about 2.5 s; Vercel's cache reported that clip first cached during run 2. Nothing in the app or the
  data changed between the runs.
- **Health check (section 8), manual run after the switch:** queued on GitHub for about 40 minutes,
  then **passed**: dashboard 200, API status ok, database 10 clips. `main`'s CI on the merge: passed.

**S19, a demo of 30 clips (section 10), 2026-12-20.**
- **Sizing replay:** 180-minute drive (289 Nexar `tune` clips, 10833.5 s), replayed in 6730 s:
  **31 clips**, one trigger each, none truncated. The first 13 are S17's sizing clips exactly (same
  triggers, start and end). The 30th clip ends at 9793.1 s and the 31st trigger is at 10589.0 s, so
  the drive is cut at **10191 s** (midpoint 10191.03), about 400 s clear of both.
- **Data run** (`demo_run --minutes 169.85 --exact`, work dir `demo-s19-run1`): 272 Nexar clips,
  exactly 10191.0 s, 138 events; replay exit 0, no frame dropped. **30 clips** cut, blurred (1880
  faces, 2118 plates) and uploaded; the verifier **confirmed 21 and rejected 9**, 30 jobs done;
  **30 of 30 positions labelled illustrative**. The replay's own timer gives 11006 s; the report's
  wall time is 51377 s because the laptop slept during the run (the drive was written at 11:10 on
  20 Dec, the replay ended at 01:27 on 21 Dec). Verifier 4080 s.
- **The first 10 are S17's 10:** in the replay log the same triggers, start and end times as S17's
  data run (10 of 10); in the snapshots the same 10 ids, and the same detections, tracks, verdicts and report sentences; what differs is timing (`infer_ms`, `run_ms`), timestamps (including the alert sentence's time) and database row ids (including its `alert:<id>` source). Corrected in S19 (bug 101): this line first said "with no other field different".
- **Gate (step 4), 2026-12-21,** on the thumbnails fix (PR #17, bug 98):
  - live, the data run's API, before the walkthrough: **30 of 30 thumbnails drawn** in 9.4 s, and in
    7.9 s at 10 Mbit/s, 7,864,320 bytes of video (256 KB a row, one request each);
  - live walkthrough, steps 1-9 including the driver report: **passed in 32.8 s**
    (`web/results/m5-s19-demo30-live-run1.json`);
  - demo mode with the new snapshot, the full Playwright suite: **19 of 19** (walkthrough 26.3 s,
    `m5-s19-demo30-demo-run1.json`; snapshot equivalence **89 queries over 30 clips identical**; 30
    thumbnails in 8.2 s, 9.7 s at 10 Mbit/s; frame sync 600 of 600).
  - The snapshot is 307 MB (30 clips); the built site 309 MB.
- **Video (step 5), 2026-12-21,** recorded by `demo.spec.ts` with `WINNOW_RECORD`, demo mode, the
  30-clip snapshot and the new tab icon (`docs/DASHBOARD.md` 7.5). Three recordings, all kept on D:
  (`s19-video/`):
  - run 1 **failed** at step 3 (the event span hidden after 5 s; step 1 took 26.3 s), load 16;
  - run 2 passed in 121.8 s, load about 12. WSL had 3.9 GB with about 1 GB free: S19's data run was
    still serving and the old `make demo` stack was up. Both were stopped (the data run's schema and
    bucket, which the stop left behind, were then dropped by hand; its snapshot is on D:);
  - run 3 passed in 96.8 s and is the video: 97.4 s, every step captioned and on screen (a frame
    every 4 s was looked at). S17's was 38.6 s; the steps wait longer here, and no step was cut or
    sped up. Converted with `ffmpeg -c:v libx264 -preset slow -crf 28 -pix_fmt yuv420p -r 25
    -movflags +faststart -an` (1280x720, 1.48 MB).
- **Dataset (step 5):** `release.py` built 158 files (312 MB). The built card was searched for every
  count of demo clips in numerals and words (bug 100): thirty / 30 everywhere. Uploaded: the 20 new
  clips one at a time, the video, then the other files in one commit, all on the first attempt; the
  last is commit `b400cefa5e4de51708549c92ee9c8d13e672093d`. Downloaded at that commit into an empty
  folder: **158 of 158 files match `SHA256SUMS`**, which is byte-identical to the build's; the only
  other file is the Hub's `.gitattributes`. `data/demo/SOURCE` pins that commit, and the `demo/`
  lines of the dataset's `SHA256SUMS` equal `data/demo/SHA256SUMS`. Older dataset commits are
  unchanged.
- **Fresh clone (step 6):** a clone of `s19-demo-30` at `c21881d` ran `make demo`: 123 files fetched
  from the new pin, all hashes match, 30 clips imported; the walkthrough against it **passed in
  55.7 s**, steps 1 and 3-9 (`web/results/m5-s19-makedemo-fresh-run1.json`).
- **Neon, scratch schema (step 7, before the merge):** the snapshot imported (30 clips) into a
  scratch schema, the ingest image read-only against it answered **89 of 89** saved checks
  identically, the schema dropped. During this check a process listing printed the database URL, password
  included, into the release session's output (bug 102).
- **Neon and the public site (step 7, after the merges), 2026-12-21.** PR #24 (scroll effects) merged
  first (`225f768`); `s19-demo-30` rebased on it (only `web/results/README.md` conflicted, both entries
  kept), CI green, merged as `29eb606`. After Vercel's build (`/demo/clips.json`: 30 entries), Neon's
  rows were replaced from the snapshot (tables emptied, 30 clips imported; the URL passed only through
  an env file). Through the public link: health `29eb606`, **89 of 89** saved searches identical, 30
  clips, a clip's video matches its id's SHA-256, `/`, `/eval`, `/demo/clips.json` and
  `/eval-data/nexar-test.json` 200, an upload refused with 503. Public walkthrough with a trace,
  run 1 **passed** in 52.1 s, steps 1 and 3-9 (`web/results/m5-s19-public-30-run1.json`). The
  scroll test against the public site, after the scroll merge: **3 of 3 passed**.
