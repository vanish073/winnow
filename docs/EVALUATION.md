# S14: full evaluation on public data (protocol)

Written on 2026-12-09, before any S14 code ran or any S14 result existed. Definitions are in
`eval/SPEC.md` (version 1.2: sections 11 and 12 were added for this shift; sections 1-10 are unchanged
from 1.1). A change after a run starts is written here, with its reason, before the next run.

PLAN S14 asks for: curves for Nexar, DoTA and a continuous drive set; per-event-type results; false
alarms per vehicle-day on the continuous set; edge numbers; and the M4 rerun on a quiet machine in the
same session as the edge numbers. Gate: **M6 numbers fixed** (every number below is produced once and
committed), resume brackets filled, and **M4 passes or its failure is reported**.

## 1. What is fixed before anything runs

- **Winnow** is the S7 version: the edge's default rule settings (frozen on Nexar `tune`), Stage 0 off,
  rising-edge triggers, `--detect-fps 5`, the deployed INT8 YOLO11n. Nothing is re-tuned on any S14
  data. Its threshold grid for each dataset comes from that dataset's `tune` split (SPEC 8), as for Nexar.
- **Baselines:** upload all, random windows (100 seeds), frame differencing, exactly as in SPEC 5.
  The accelerometer baseline needs IMU data that no public set here has (PLAN section 2): not run.
- **One test run per dataset.** Each `test` run below is made once, logged in
  `eval/results/TEST_RUNS.md`, and reported whatever it shows. A failed run (crash, missing input) is
  logged too, with the reason, before it is repeated.

## 2. Synthetic continuous drives (`nexar-cont1`, `nexar-cont4`)

Built per SPEC 11 from the Nexar clips and the replay logs that already exist (S7). Nothing is
replayed again: the test logs are the ones from the single Nexar test run (commit 0daa966), and only
the arrangement and the scoring are new. The user agreed on 2026-12-09 that this is a new benchmark
and not a second look at the Nexar test result.

Expected shape (from the split files): Nexar `test` has 516 negatives (5.42 h) and 525 positives, so
`nexar-cont1` has 5 positives a drive (105 drives) and `nexar-cont4` 22 (23 drives, 19 positives left
out). `tune` has 234 negatives (2.42 h): 2 a drive (112 drives) and 10 (22 drives, 5 left out).

Order:
1. Code and unit tests for the construction (hand-made clips: offsets, event and signal shifts,
   leftover count, determinism from the seed).
2. **Approximation check, on `tune` only:** SPEC 11 scores per-clip signals laid end to end. To see how
   far that is from a real continuous replay, drive 0 of `nexar-cont4` (tune) is written as one video
   (`make_drive`), replayed once with the same edge settings, and its triggers are compared with the
   virtual drive's at three thresholds (the grid's 25th, 50th and 75th percentile): the share of
   virtual triggers with a real trigger within 1 s, and the reverse. Reported, not a gate: the test
   numbers use SPEC 11 as written whatever this shows.
3. `tune` runs of both datasets (threshold grids are Nexar `tune`'s, so these only check the pipeline).
4. One `test` run of each.

Reported: the curve and Recall@B with intervals (SPEC 9, the bootstrap caveat of SPEC 11), FA per
vehicle-day for every swept point, recall at FA ≤ 1, 3 and 5 per vehicle-day, the achieved event rate
and the number of positives left out.

## 3. DoTA

**Dropped on 2026-12-09, before any DoTA result (user decision).** The first encoding kernel failed:
every Google Drive link in the authors' README (the 55 GB archive, the split folder and both
auxiliary folders) returns 404, and the access requests on their GitHub (issues #43-#47, the latest
opened today) are unanswered. Only the annotations are still public. Rebuilding the frames from
the YouTube URL list was rejected (YouTube's terms, removed videos, frame alignment not guaranteed).
DoTA moves to future work. SPEC 12, `ml/kaggle/jobs/dota_encode.py` and the plan below are kept
unchanged for when access returns. The steps below were not run.

1. **Encoding on Kaggle** (user decision, 2026-12-09; PLAN D17: large raw downloads never touch the
   laptop). A CPU kernel per archive part downloads the authors' frames from Google Drive (6 parts),
   muxes each clip's JPEGs into a 10 fps video without re-compression and runs `eval/reencode.sh`
   unchanged (SPEC 12). Each kernel outputs one stored zip of reference MP4s and a manifest (clip,
   frames, bytes, SHA-256, ffmpeg and x264 versions). The laptop downloads the zips to
   `/mnt/d/winnow-data/dota/ref` (about 25 GB expected) and checks every hash.
2. **Checks before any scoring:** every annotated clip has an MP4, frame count = `num_frames` (a
   mismatch is listed and the clip excluded with its count reported), and `prepare.segment_bytes`
   accepts every file.
3. Split file `eval/splits/dota.csv` by SPEC 8, its hash added to `eval/splits/LOCK`, committed
   before any DoTA replay.
4. `prepare` (segment bytes and frame-differencing signal) and `run_edge` (the S7 replay settings) on
   both splits, locally.
5. `tune` run: fixes the frame-differencing and Winnow threshold grids.
6. One `test` run. Per-event tables: recall per DoTA category and by `ego_involve`, at Winnow's
   Recall@5% operating point and at random's matching budget.

## 4. Per-event-type results

Nexar has no event types (collisions and near-misses are one label), so per-type results were to come
from DoTA (section 3, step 6). With DoTA dropped, **no public per-type results exist this shift**; that
is reported as such, with the reason. The S7 Nexar test result is not re-scored. India-specific types
(`wrong_side`, `animal_on_road`, `two_wheeler_weave`) have no labelled public data yet; that row is
reported as "no data".

## 5. Edge numbers and M4 run 4 (one quiet sitting)

**Machine state (user decision, 2026-12-09):** the laptop is plugged in, other applications are
closed, Windows is set to best performance, and nothing else runs from this side: no builds, no
replays, no Kaggle downloads. The load average is recorded before and after each run.

1. **M4 run 4:** `docs/VERIFIER.md` section 6, run 3's protocol unchanged (verifier as a batch after
   the drive, one thread on core 11; edge on one pinned core; UCC 5G proxy trace, 80 MiB budget, 15%
   reserve; buttons after events 1, 16 and 31). The only change is the quiet machine. Run once and
   reported whatever the outcome. If every check passes, M4 passes **on a proxy trace**; the real
   commute trace (not recorded, user, 2026-12-09) remains the one open condition.
2. **Edge numbers** (SPEC 9 "Edge"), right after run 4, in the `winnow-edge` image with
   `--cpus=1 --cpuset-cpus=2 --memory=1g --network none` (an x86 core: **proxy**, PLAN D10), on
   `drive-pos10m.mp4` (the S8 input): one run with the S7 defaults and no clips, and one with clips and
   blur. Reported: detector fps, per-stage latency p50/p95/p99, drop rate, model file size, CPU time,
   peak memory. Each run is made once.

**Changed on 2026-12-10, after M4 run 4 and before any edge number was read.** M4 run 4 finished at
00:06 and its result stands. The first edge run (no clips) was cut off about 5 minutes in, at 00:11,
when Windows Update restarted the laptop. Its partial log is set aside unread as void, and the second
edge run had not started. So:
- Both edge runs are made from the start in a new sitting, under the same machine state. "Once" means
  one complete run each; a run the machine cuts off is logged here and repeated.
- They are no longer "right after run 4". They also run on an updated Windows (December security
  update and a Dell firmware update were installed by that restart), so they are not compared with
  run 4 as if made on the same machine state.
- The script checks the machine before it starts (plugged in, best performance, no restart pending)
  and writes its load log to the data disk, not `/tmp` (docs/BUGS.md #83).
- The continuous-drive runs of section 2 are made first, since they need no quiet machine.

Both edge runs were made on 2026-12-12 and completed (`edge/results/README.md`, S14).

## 6. Results

Written to `eval/results/` (curves, `TEST_RUNS.md`, `NOTES.md`), `edge/results/README.md` (edge
numbers, M4 run 4) and the PLAN's resume brackets.

## 7. Numbers for the README and the resume bullets

The brackets of `docs/BRIEF.md`'s templates, each with its source. Only these values are used.

| Bracket | Value | Source |
|---|---|---|
| X, Y, Z: events captured, bytes uploaded, frame differencing at the same budget | **15.2%** [13.0, 16.3] of events at **5%** of bytes, against **4.2%** for frame differencing and 8.1% for random windows. Nexar test, 1,041 real dashcam clips | `eval/results/nexar-test.json` |
| The same on synthetic continuous drives (always called synthetic) | 21% of events at 5% of bytes, against 3% and 5%; about 50 false clips per 8 h vehicle-day | `eval/results/nexar-cont{1,4}-test.json` |
| N hours of own dataset, K recall points over the accelerometer | **Not available**: no own footage and no public set with IMU data. The bullet is dropped, not filled | PLAN section 2 |
| A -> B: fine-tuning on Indian roads (IDD val) | mAP50 **0.295 -> 0.490** on the 7 shared classes. AP50: two-wheelers 0.328 -> 0.619; autorickshaws 0.621, a class COCO lacks | `ml/results/README.md` |
| C: quantization cost | **1.5 points** of mAP50 (0.506 -> 0.491), INT8 3.3 MB against 10.7 MB | `ml/results/README.md` |
| D: detector fps on one core | **5 fps, 0 frames dropped** in real time on one x86 laptop core in a container, with clipping and blur (inference p50 53 ms; a proxy for a vehicle box) | `edge/results/README.md`, S14 |
| Scheduler over a real network trace | M4 passed on a **public 5G trace** (UCC), not the project's own; 74.4 of 83.9 MB used | `eval/results/m4-run4.json` |
