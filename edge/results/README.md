# Edge results

## S6 tracker on KITTI Tracking (2026-12-04)

**Data.** KITTI Tracking training sequences (CC BY-NC-SA 3.0, never committed): 0004 (Car) and
0017 (Pedestrian) for tuning, 0011 and 0016 for testing. The split was written and locked
(`eval/splits/kitti_tracking*.csv`, `eval/splits/LOCK`) before any tracker run; 0017 was added as
a second tune sequence after the test run (see "History" below). Frames were encoded to H.264 at
10 fps with 1 s GOPs, the same way as other reference video, and replayed with
`winnow_edge replay --speed 0 --no-stage0 --detect-fps 10` in the CPU-limited container, so the
detector saw every frame and dropped none.

**Scoring** (`eval/winnow_eval/mot.py`, py-motmetrics 1.4.0) follows the KITTI devkit's rules:
match at IoU ≥ 0.5; Car and Pedestrian scored separately; truncated, heavily occluded (> 2),
short (< 25 px), neighbouring-class (Van, Person_sitting) and DontCare objects are ignored, and a
hypothesis on one of them is dropped rather than counted as a false positive. It approximates the
devkit's CLEAR-MOT numbers. It is not the official KITTI (HOTA) evaluation and is not comparable
with the leaderboard.

**Tuning.** `eval/winnow_eval/tune_tracker.py` re-runs only the tracker on the saved detections
for each setting. The objective was fixed before searching: mean over the tune sequences of
mean(MOTA, IDF1). The final grid had 256 settings; the defaults in `include/winnow/tracker.hpp` are
its best point, plus `people_center_gate = 0`, compared separately on 0017.

### Final tracker on the tune sequences

| Tune sequence / class | MOTA | IDF1 | ID switches | FP | Misses | Objects |
|---|---|---|---|---|---|---|
| 0004 / Car | 0.906 | 0.948 | 4 | 8 | 52 | 679 |
| 0017 / Pedestrian | 0.688 | 0.800 | 12 | 65 | 163 | 770 |

The first defaults (before any tuning) ranked 193rd of the 256 settings (objective 0.613 vs 0.830).

### Test sequences

**Official test result: one run with the settings frozen after tuning on 0004 only** ("v1": NMS 0.5
in every family, no centre fallback, Kalman box reported):

| Test sequence / class | MOTA | IDF1 | ID switches | FP | Misses | Objects |
|---|---|---|---|---|---|---|
| 0011 / Car | 0.601 | 0.722 | 25 | 193 | 645 | 2,164 |
| 0011 / Pedestrian | −0.318 | 0.276 | 0 | 111 | 146 | 195 |
| 0016 / Car | 0.201 | 0.178 | 6 | 0 | 662 | 836 |
| 0016 / Pedestrian | 0.511 | 0.545 | 33 | 265 | 667 | 1,974 |

**The final tracker on the same test sequences (not a clean test).** After the official run I
added the centre fallback and detection-box reporting (found with perfect boxes, below), re-tuned
on 0004 and 0017, and then looked at the test sequences again. Seeing the pedestrian numbers drop
there, I compared `people_center_gate` values *on the tune sequences* and turned it off for
people. That decision was prompted by test results, so these numbers are not an unbiased test:

| Test sequence / class | MOTA | IDF1 | ID switches | FP | Misses |
|---|---|---|---|---|---|
| 0011 / Car | 0.608 | 0.746 | 24 | 198 | 626 |
| 0011 / Pedestrian | −0.313 | 0.270 | 1 | 110 | 145 |
| 0016 / Car | 0.169 | 0.175 | 6 | 33 | 656 |
| 0016 / Pedestrian | 0.490 | 0.537 | 38 | 285 | 683 |

### Perfect boxes: the tracker alone

`eval/winnow_eval/oracle.py` writes a log whose detections are the labelled boxes; `winnow_edge
track` on it measures the tracker with a perfect detector.

| Sequence / class | v1 MOTA / IDF1 / IDSW | Final MOTA / IDF1 / IDSW |
|---|---|---|
| 0004 / Car | 0.863 / 0.903 / 30 | 0.960 / 0.975 / 4 |
| 0004 / Pedestrian | 0.234 / 0.350 / 1 | 0.906 / 0.927 / 1 |
| 0017 / Pedestrian | — | 0.930 / 0.884 / 2 |
| 0011 / Car | 0.976 / 0.988 / 1 | 0.980 / 0.973 / 7 |
| 0011 / Pedestrian | 0.867 / 0.918 / 2 | 0.867 / 0.918 / 2 |
| 0016 / Car | 0.995 / 0.998 / 0 | 0.995 / 0.998 / 0 |
| 0016 / Pedestrian | 0.809 / 0.722 / 25 | 0.815 / 0.720 / 23 |

### Compared with a Python reference

`eval/winnow_eval/sort_ref.py` is SORT (Bewley et al. 2016) written from the paper with NumPy and
SciPy: an independent implementation with the paper's settings (max age 1 frame, 3 hits, IoU 0.3),
not tuned here, run per class on exactly the same detections (`mot.py --log`).

| Sequence / class | Final C++ MOTA / IDF1 / IDSW | Reference MOTA / IDF1 / IDSW |
|---|---|---|
| 0004 / Car (tune) | 0.906 / 0.948 / 4 | 0.744 / 0.506 / 32 |
| 0017 / Pedestrian (tune) | 0.688 / 0.800 / 12 | 0.579 / 0.598 / 42 |
| 0011 / Car (test) | 0.608 / 0.746 / 24 | 0.504 / 0.626 / 61 |
| 0011 / Pedestrian (test) | −0.313 / 0.270 / 1 | −0.318 / 0.264 / 8 |
| 0016 / Car (test) | 0.169 / 0.175 / 6 | 0.178 / 0.135 / 13 |
| 0016 / Pedestrian (test) | 0.490 / 0.537 / 38 | 0.394 / 0.356 / 125 |

On the official v1 test run the C++ tracker also led where the detector gives it something to
track: 0011 Car 0.601 / 0.722 and 0016 Pedestrian 0.511 / 0.545. With perfect boxes the reference
scores 0.887–1.000 MOTA except 0004 pedestrians (0.234, the same fast-lateral-motion failure as
v1), a sign that it works. It **beats** the final C++ tracker on perfect crowded pedestrians
(0016: 0.976 vs 0.815), because it does no NMS: that is the merge cost below.

### What the numbers say

- **Most errors are the detector's.** With perfect boxes the final tracker scores MOTA 0.91–0.96
  on the tune sequences; with the IDD-trained detector, 0.69–0.91. On 0016, tracks cover 832
  of 836 scored car instances with perfect boxes but only 174 with the detector's (v1), so no
  tracker setting can lift that row.
- **Pedestrians on 0004 and 0011 are detector-limited.** KITTI's people are small and often at the
  image edge; the detector was trained on IDD, where people look different.
- **NMS at 0.5 merges people walking together** (docs/BUGS.md #37). On perfect 0016 boxes it costs
  346 matches (1,602 vs 1,948 with it off); with the real detector, 0.5 still scored best on the
  pedestrian tune sequence because duplicate boxes cost more. A detector with better per-class NMS
  would let this go up.
- **The first defaults were badly wrong** and the gains came from three changes, each found by
  looking at failures: NMS within a family (duplicate same-class boxes, BUGS #34), the centre
  fallback and detection-box reporting (fast lateral movers, BUGS #36).
- Tracking is cheap: median 0.012 ms per frame in the gate below, 0.025–0.037 ms in the KITTI runs.

### History

1. Tune on 0004 only (96 settings, Car): first defaults ranked 85th (MOTA 0.648, IDF1 0.522, 46
   switches); best MOTA 0.854, IDF1 0.911, 9 switches. Frozen as v1 and run once on 0011 and 0016
   (the official test table).
2. Perfect-box runs showed fast lateral movers breaking into new tracks (BUGS #36). Fixed, and
   0017 locked as a pedestrian tune sequence, since 0004 has too few people to tune on (64
   objects).
3. Re-tuned on 0004 + 0017 (256 settings). v1 ranked 4th (0.818); the best was 0.830.

## S14 edge numbers (M6): one CPU core in a container, final code (2026-12-12)

Protocol: `docs/EVALUATION.md` section 5, written before the runs. The first attempt on 2026-12-10
was cut off by a Windows Update restart; its partial log was set aside unread and both runs were
repeated whole (docs/BUGS.md #83). Machine checked by the script before it started: on mains power,
best performance, no restart pending, no other applications. Load average 0.00 before the first run.

`winnow-edge` image built 2026-12-09 from the S14 branch, `--cpus=1 --cpuset-cpus=2 --memory=1g
--network none`, on core 2 of an i5-1235U: an x86 laptop core, **a proxy for a vehicle box** (PLAN D10).
Input `drive-pos10m.mp4` (the S8 drive: 618.0 s, 1280×720, 30 fps). S7 defaults: Stage 0 off,
detection at 5 fps, INT8 YOLO11n (3.3 MB, SHA-256 `1b1a422e…`, the same inside the image).
Each run made once. Logs: `/mnt/d/winnow-data/edge-s14/` (not committed; the drive contains Nexar clips).

| | Detection, tracking, risk | + clips and blur |
|---|---|---|
| Wall time for 618.0 s of media | 619.0 s | 619.1 s |
| **Frames offered → detected (dropped)** | **3,091 → 3,091 (0)** | **3,091 → 3,091 (0)** |
| GOPs decoded / skipped for overrun | 629 of 629 / 0 | 629 of 629 / 0 |
| Recording lag p99 / max | 3.5 / 7.5 ms | 5.0 / 18 ms |
| Decode per 1 s GOP p50 / p99 | 98 / 215 ms | 146 / 228 ms |
| Inference p50 / p90 / p99 | 41 / 62 / 97 ms | 53 / 88 / 113 ms |
| Tracking + risk p50 / p99 | 0.014 / 0.058 ms | 0.016 / 0.064 ms |
| Analysis lag per GOP p50 / p99 | 131 / 248 ms | 181 / 262 ms |
| End-to-end (capture → tracks and risk) p50 / p99 | 1,041 / 1,117 ms | 1,053 / 1,135 ms |
| CPU time (user + sys) | 184.2 s (29.8% of the core) | 397.2 s (64.2%), of which blur 164.8 s |
| Peak memory | 129 MiB | 398 MiB |
| Clips / lead-up lost / blur per clip p50, max | | 4 / 0 / 66, 70 s |

- **The detector runs at 5 fps with no frame dropped**, on one core, with or without clipping and
  blurring. That is the rate it was configured for, not its ceiling. Inference alone at p50 would allow
  about 24 fps (41 ms), but decoding every frame for the ring buffer is the larger cost.
- End-to-end latency is about 1 s, and almost all of it is the GOP: frames are analysed once their
  1 s GOP is complete.
- Against S8's run of the same drive (`gate-s8-2026-12-07.jsonl`): the same 20 risk events, the same
  highest risk (0.861) and the same 4 clips. Detections differ by 13 boxes in 13,980, because S8 dropped
  9 frames and this run none. Since S8 the code gained the clip-history fix (S11) and clip metadata (S13).
  Inference p99 with clips is 113 ms against S8's 215 ms.
- Single runs on a laptop: S11's runs showed this core can slow 2-4× for a minute when the machine is
  busy. These numbers are for a quiet machine.

## S11 gate (M4): verifier, alerts and config push, 30 min under a byte budget (2026-12-09) — passed on a proxy trace in run 4 (S14)

Protocol: `docs/VERIFIER.md` section 6, written before the runs; changes between runs were written
there before the next run. Drive `drive-pos30m` (46 Nexar tune clips, 46 events, 1800.7 s) in real
time on one pinned core with blur; uploads through the UCC 5G proxy trace (3 Mbit/s; the user's
commute trace is not recorded yet, so M4 could at best pass "on a proxy trace"); 80 MiB budget, 15%
reserve; buttons 2 s after events 1, 16 and 31; verifier YOLO11m fp32 (IDD val mAP50 0.606). Reports:
`eval/results/m4-run{1,2,3,4}.json`. Runs 1-3 are S11's; run 4 is S14's, on a quiet machine.

| Check | Run 1: verifier live, 4 threads | Run 2: live, 1 thread | Run 3: batch after the drive | Run 4: as run 3, quiet machine |
|---|---|---|---|---|
| **Edge in real time** (reader never > 1 s behind) | ✗ max 1.22 s, 10.6% dropped | ✗ 1.50 s, 5.0% | ✗ 2.58 s, 2.4% | **✓ 0.59 s, 0.3%** |
| Ledger / bytes through the proxy ≤ 83.9 MB | ✓ 64.6 / 64.0 MB | ✓ 75.4 / 74.9 | ✓ 74.8 / 74.2 | ✓ 75.0 / 74.4 |
| Budget binds (clips refused for room) | ✓ 5 of 11 | ✓ 5 of 12 | ✓ 5 of 12 | ✓ 6 of 13 |
| Every uploaded clip verified | ✓ 6 (3 confirmed) | ✓ 7 (4) | ✓ 7 (4) | ✓ 7 (4) |
| Alerts and hard examples match the verdicts | ✓ | ✓ | ✓ | ✓ |
| Clips carry config 1; v2 pushed and used | ✓ | ✓ | ✓ | ✓ |
| Event-to-alert, driver (button) | 205, 406, 557 s | 207, 709, 887 s | 214, 260 s | 195, 215 s |
| Event-to-alert, confirmed | 455 s | 494, 752 s | 1390, 1936, 2615 s (incl. 689-1229 s waiting for the batch) | 1263, 1809, 2432 s (incl. 672-1087 s waiting) |

**M4 passes on a proxy trace (run 4).** In the three S11 runs the edge fell more than 1 s behind real
time at least once and every other check passed. Run 4 repeated run 3's protocol on a quiet machine
(decided before it ran, `docs/EVALUATION.md` section 5), and every check passed.

- **Run 1 → 2:** the overruns coincided with the 4-thread verifier sharing the 15 W laptop
  (docs/BUGS.md #62). One thread helped (19 → 4 overruns) but did not fix it.
- **Run 3** took the verifier off the machine during the drive and still failed: for about 80 s
  (drive time 1480-1560 s) the edge's INT8 inference ran 2-4× slower (median 140-310 ms against 73 ms
  for the whole run, peaks 2.4 s) with the same work, so the core itself slowed: thermal limits or
  Windows-side activity under WSL2; the bench cannot tell which. S8's 10-minute real-time run passed;
  30 minutes on this laptop did not.
- **What the time goes to:** for driver alerts, 7 s to the end of the clip window, 80-150 s
  blurring at nice 19 on the edge core (up to 13 min when the core was loaded), about 100-120 s to
  upload 10.5 MB at 3 Mbit/s, under 1 s from the database to the stream. Confirmed alerts add the
  verifier: 134-158 s per clip on one laptop thread (2-4 min live; queued behind each other in the
  batch).
- **Severe clips can be refused:** five clips were severe (button or risk ≥ 0.8), 52 MB together, so
  in run 3 the third button clip found the day's budget spent. The budget is a hard cap by design; the
  reserve only orders severe clips first (docs/BUGS.md #61).
- **Bug found and fixed:** run 2 lost a severe clip's value when blurring fell 13 minutes behind
  (docs/BUGS.md #63). Run 3, with the fix, uploaded that clip with its value (0.904).

- **Run 4** ran with the laptop plugged in and Windows on best performance (both confirmed afterwards
  from the Windows event log and registry). The core held its speed: median inference 50 ms against
  73 ms in run 3, and no decode overruns. The code was current, not run 3's: S12-S13 added clip
  metadata, a frame-rate fix in the demuxer and the search and report services. Detection, tracking,
  risk, clipping and blurring did not change, so the bench is the likely cause of run 3's slowdown.
  Run 4 cut one clip more (at 1538 s), inside the stretch where run 3 was dropping frames.
- **What run 4 does not show:** it is one pass in four runs, on an x86 laptop core. The edge keeps up
  when the core holds its clock, and the margin is gone when it does not. A vehicle box that throttles
  would fail as runs 1-3 did. The load average was 0.27 just before the start; the log of it after
  the run was lost (docs/BUGS.md #83).

Open for M4: the real commute trace, and a run on edge hardware.

### S11 feedback iteration (2026-12-09)

`drive-mixed30m` (48 Nexar tune clips, 25 events, 1836 s), replayed as fast as possible under edge
config 1 (threshold 0.393624), every clip uploaded and verified, then the feedback rule once
(target precision 0.5, at least 5 clips, raise only; `docs/VERIFIER.md` section 5). Report:
`eval/results/feedback-run.json`.

- The edge cut 6 clips; the verifier confirmed 3. Measured precision 3/6 = 0.50 meets the target, so
  the rule **kept the threshold** and published nothing; no second round.
- Against the labels (read only afterwards): the 3 confirmed clips all hold an event; of the 3
  rejected, 2 hold an event and 1 is a false alarm. The verifier was strict, not lenient: the edge's
  precision by the labels was 5/6. Both missed events scored exactly 0 on the verifier: replaying a
  clip samples different frames than the drive did, and the tracks that made the edge's risk never
  formed (`docs/VERIFIER.md` section 1). Rejected clips are therefore stored as hard examples for
  review, not as confirmed negatives.

## S10 gate: edge -> ingest over a replayed trace, S3 + Postgres, server kill -9 (2026-12-07)

Gate written before the code: `docs/INGEST.md` section 4 (the self-kill hook was added after trial 1,
see below). Raw report: `eval/results/ingest-gate.json`. Local stack: Postgres 18/PostGIS and
SeaweedFS S3 (`infra/docker-compose.yml`), the same code that runs against Neon and R2 under Plan B.

**Passed.**

Run: `winnow_edge replay` on `drive-pos10m.mp4` (16 Nexar tune positives, 618 s; as fast as
possible, blur on), with the button pressed at 60 s and 420 s. It cut and blurred 6 clips (4 by risk,
2 by the button; 60.6 MiB) and queued each with its meta. The real uploader sent them through the
trace replayer (trace `B_2019.12.16_07.22.43`, 3 Mbit/s median uplink, 4x speed, 256 KiB chunks) to
the ingest service in S3 + Postgres mode.

| Gate check | Result |
|---|---|
| End to end | 6 of 6 queued clips in S3 once, byte-identical (SHA-256 = id); 6 `clips` rows equal to the edge's meta (vehicle, drive, window, triggers, value, button); 5 `events` and 103 `track_summaries` rows equal to the meta; no upload left open; no chunk objects left |
| Idempotent under repeats | uploader rerun, clips re-added (same queue ids), a fresh queue of the same files with different meta (0 chunks sent, all done), a create again (200, complete), an accepted chunk sent again (409): rows and objects unchanged |
| Server survives kill -9 | 10 random SIGKILLs, each with an upload open; 16 self-kills inside the storage windows (7 between a chunk's S3 write and its commit, 9 between the finished clip's S3 write and its record); 28 service starts, one per death; the uploader finished (32 failed requests, all retried) |

**Trial 1** (same run without the self-kill hook) also passed every check, but all 10 random kills
landed while the service was reading a chunk body, so the two storage windows were never hit
(docs/BUGS.md #57). The recorded run is the second, the first with the hook.

Reproduce (stack up with `make stack-up`; Go binaries from `go build ./cmd/...` in `ingest/`):

```
cd eval
python -m winnow_eval.ingest_gate --edge ../edge/build-rel/winnow_edge --ingest <ingest> --tracereplay <tracereplay> \
  --winnowctl <winnowctl> --video <in>/drive-pos10m.mp4 --model ../edge/models/winnow_yolo11n_int8.onnx \
  --face-model ../edge/models/face_detection_yunet_2023mar_dynamic.onnx \
  --plate-model <models>/yolo-v9-t-640-license-plates-end2end.onnx --button-at 60 --button-at 420 \
  --trace <traces>/ucc5g-ul3000/B_2019.12.16_07.22.43.csv --work <empty dir> > results/ingest-gate.json
```

## S9 gate: uploads within a budget, severity first, kill -9 without duplicates (2026-12-07)

Protocol, rules and gate written before any run: `docs/UPLOAD.md` (sections 4 and 5). Raw results:
`eval/results/upload-sim.json` and `eval/results/upload-kill.json`. **Network traces are a proxy:**
Irish 5G/LTE driving traces (Raca et al., MMSys 2020) that measure downlink, with their shape kept and
their level scaled to a stated uplink median. No Indian uplink trace exists yet (`tools/netlog`).

**Passed.**

| Gate check | Result |
|---|---|
| Never over budget | 0 requests past the day's budget in 160 simulated runs (80 grid runs x 2 schedulers, 480 days), checked at every request |
| Severity jumps the queue | every admitted severe clip was the next request; no severe clip refused while it fitted |
| kill -9 resumes without a duplicate | 28 kills (20 in the middle of a chunk, seen as cut chunks on the server), 29 client runs: 8 of 8 clips stored once and byte-identical, no upload left open, all done in the queue |

kill -9 run (`upload_gate kill`, real client, server and replayer; trace `B_2019.12.16_07.22.43` at
3 Mbit/s median, 2x speed): 64 MiB of clips, 68.1 MiB through the replayer. The 4.1 MiB (6.3%) extra
is chunks sent again after kills plus headers, within the allowance of one chunk plus headers per kill
(7.7 MiB). The ledger booked 70.6 MiB, more than went through, so the hard cap never undercounts.

**Scheduler against the hindsight optimum** (value uploaded per day as a fraction of an exact 0/1
knapsack over the day's arrivals with the whole budget, ignoring the link: an upper bound). Clips:
Winnow's 42 clips on the Nexar tune split (5.0% of its footage, 12% severe), drawn at random at the
stated arrival rate, plus 2 button presses a day. Mean over 10 seeds (min in brackets):

| Uplink | Budget/day | Arrivals/h | Clips/day | Winnow scheduler | Greedy first-come | Budget used W / G | Severe upload p50 / p95 |
|---|---|---|---|---|---|---|---|
| 1 Mbit/s | 100 MiB | 6 | 49 | **0.78** (0.74) | 0.77 (0.70) | 0.94 / 0.95 | 79 / 177 s |
| 1 Mbit/s | 100 MiB | 30 | 235 | **0.71** (0.68) | 0.70 (0.64) | 0.94 / 0.95 | 70 / 227 s |
| 1 Mbit/s | 500 MiB | 6 | 49 | 0.90 (0.87) | **0.94** (0.92) | 0.84 / 0.90 | 79 / 171 s |
| 1 Mbit/s | 500 MiB | 30 | 235 | **0.83** (0.81) | 0.79 (0.77) | 0.99 / 0.99 | 75 / 210 s |
| 3 Mbit/s | 100 MiB | 6 | 49 | **0.78** (0.74) | 0.76 (0.70) | 0.94 / 0.94 | 29 / 88 s |
| 3 Mbit/s | 100 MiB | 30 | 235 | **0.71** (0.69) | 0.70 (0.64) | 0.94 / 0.95 | 33 / 100 s |
| 3 Mbit/s | 500 MiB | 6 | 49 | 0.90 (0.87) | **0.94** (0.92) | 0.84 / 0.90 | 31 / 74 s |
| 3 Mbit/s | 500 MiB | 30 | 235 | **0.83** (0.81) | 0.79 (0.77) | 0.99 / 0.99 | 32 / 95 s |

- **The threshold helps a little, and only when the budget is tight.** With many more clips than
  budget, Winnow's scheduler gets 1-4 points more value than first-come and a better worst seed.
  When the budget nearly covers the day's clips (500 MiB, 6 per hour), its threshold turns away clips
  that would have fitted: 84% of the budget used against 90%, and 4 points less value. The tune
  pool's values span only a factor of 3.1 per MiB, which limits what any value-aware rule can gain.
- **The link was never the limit here:** the same value at 1 and 3 Mbit/s. 500 MiB over a 7.8 h day
  is about 150 kbit/s on average.
- **Severe clips upload in about the time the clip itself takes** at the link's rate (a 10.5 MB clip:
  about 28 s at 3 Mbit/s). This is from the cut clip; on the device, blurring adds about 80 s first
  (S8 gate).
- Not shown by this: whether 6 or 30 clips per hour is realistic for an ordinary day (Nexar tune is
  half crashes), and how an Indian uplink behaves. Both need own drives.

Reproduce:

```
cd eval
python -m winnow_eval.nettrace ucc5g --zip <dir>/5G-production-dataset.zip --uplink-kbps 1000 --out <traces>/ucc5g-ul1000  # and 3000
python -m winnow_eval.upload_sim pool --meta <nexar meta> --derived <derived/nexar> --logs <derived/nexar-edge> --edge ../edge/build-rel/winnow_edge --out <pool.json>
python -m winnow_eval.upload_sim run --pool <pool.json> --traces <traces> --edge ../edge/build-rel/winnow_edge --work <dir> --out results/upload-sim.json
python -m winnow_eval.upload_gate kill --edge ../edge/build-rel/winnow_edge --ingest <ingest> --tracereplay <tracereplay> \
  --trace <traces>/ucc5g-ul3000/B_2019.12.16_07.22.43.csv --work <empty dir> > results/upload-kill.json
```

## S8 gate (M3): event clips with blurring, in real time on one CPU (2026-12-07)

**Input:** `drive-pos10m.mp4`, 16 Nexar **tune** positives joined into one 618 s drive (1280 x 720,
30 fps; `eval/winnow_eval/make_drive.py`). Each source clip has one labelled event. **Box:** as below
(`--cpus=1 --cpuset-cpus=2 --memory=1g --network none`), S7 defaults plus `--clips` with blurring:
face, plate and vehicle models from the image, the blur worker at nice 19 in the same CPU limit.
Raw summary, clip and blur lines: `gate-s8-2026-12-07.jsonl`. Clip checks:
`eval/winnow_eval/clip_gate.py`. Nothing else heavy ran on the machine (background CPU not measured).

**Gate:** ffprobe validates every clip, and each clip holds at least 15 s of lead-up before its
trigger. **Passed.**

| Clip | Window (s) | Lead-up before trigger | Frames | ffprobe + full decode, keyframe first, frames and duration match |
|---|---|---|---|---|
| 0 | 146.7 - 167.7 | 15.5 s | 630 | ok |
| 1 | 261.9 - 282.9 | 15.9 s | 630 | ok |
| 2 | 334.4 - 355.5 | 15.4 s | 632 | ok |
| 3 | 501.8 - 522.8 | 15.8 s | 630 | ok |

Real time with clips and blurring on:

| | S8: clips + blur | S7 (no clips) |
|---|---|---|
| Wall time for 618.0 s of media | 619.1 s | 617.5 s |
| Recording lag p99 / max | 5.6 / 44 ms | 3.4 / 234 ms |
| GOPs decoded / skipped for overrun | 629 of 629 / 0 | 626 of 626 / 0 |
| Frames offered → detected (dropped) | 3,091 → 3,082 (9, 0.29%) | 3,083 → 3,081 (2, 0.06%) |
| Inference p50 / p99 | 55 / 215 ms | 43 / 155 ms |
| End-to-end p50 / p99 | 1,056 / 1,274 ms | 1,044 / 1,179 ms |
| CPU time (user + sys) | 444.3 s (71.8% of a core), of which blur 180.1 s | 219.6 s (35.6%) |
| Peak memory | 398 MiB | 124 MiB |
| Clips / triggers / lead-up lost to the ring | 4 / 4 / 0 | |
| Blur per clip p50 / max | 77 / 80 s | |
| Blurred clip final, after its window ends, p50 / max | 80 / 81 s | |
| Ring buffer peak / blur backlog max | 32.5 MiB / 1 clip | |

- **Recording never waited:** no GOP overruns, recording lag at most 44 ms. Blurring takes the CPU
  the real-time threads leave, so it costs the detector a little: 9 dropped frames instead of 2, and
  slower inference at the tail. The real-time rule (the reader never more than 1 s behind) holds.
- **A blurred clip is ready about 80 s after its window closes,** about 3.7x the clip's 21 s, on the
  leftover share of one core. Four clips in ten minutes never queued more than one behind.
- **Blur counts here say nothing about privacy:** Nexar's released video already has its plates
  greyed out (docs/BUGS.md #46). The visual check is on IDD: `blur_spot_check.md`.
- **Lead-up before the event itself** (informational, `clip_gate.py --drive-json`): of the 16
  labelled events, 4 had a trigger within [onset - 15 s, end + 5 s] (the S7 operating point is set for
  about 5% of bytes, so most events don't trigger). Three event onsets are inside a clip, with 15.1,
  12.2 and 10.5 s of video before the onset: the trigger fires on closing speed, sometimes a few
  seconds into the event. The fourth trigger came 7.6 s before its event, and the clip ended 1.9 s
  before the onset. Recall belongs to the S7 test run (`eval/results/TEST_RUNS.md`), not this gate.

Reproduce (the output folder must be writable by uid 10001):

```
docker run --rm --network none --cpus=1 --cpuset-cpus=2 --memory=1g -v <in>:/in:ro -v <out>:/data winnow-edge \
  replay --video /in/drive-pos10m.mp4 --model /models/winnow_yolo11n_int8.onnx --detect-fps 5 \
  --log /data/gate.jsonl --clips /data/clips --face-model /models/face_detection_yunet_2023mar_dynamic.onnx \
  --plate-model /models/yolo-v9-t-640-license-plates-end2end.onnx
cd eval && uv run python -m winnow_eval.clip_gate --log <out>/gate.jsonl --clips <out>/clips --drive-json <in>/drive-pos10m.json
```

## S7 gate: the same drive in real time with the risk rules, Stage 0 off (2026-12-07)

Same input, box and command as the S5 and S6 gates below, now with the S7 defaults: Stage 0 off
(every GOP decoded, since skipping GOPs cost recall on Nexar tune: `eval/results/NOTES.md`), tracker
and risk rules in the detector thread. Raw summary: `gate-s7-2026-12-07.jsonl`. Nothing else ran on
the machine. **Passed:**

| | Stage 0 off, tracker + risk on |
|---|---|
| Wall time for 616.6 s of media | 617.5 s |
| Recording lag p99 / max | 3.4 / 234 ms |
| GOPs decoded / skipped for overrun | 626 of 626 / 0 |
| Frames offered → detected (dropped) | 3,083 → 3,081 (2, 0.06%) |
| Inference p50 / p90 / p99 | 43 / 84 / 155 ms |
| Tracking + risk rules p50 / p99 / max | 0.014 / 0.085 / 4.1 ms |
| End-to-end (capture → tracks and risk) p50 / p99 | 1,044 / 1,179 ms |
| Risk events (all types) / highest frame risk | 10 / 0.267 |
| CPU time (user + sys) | 219.6 s (35.6% of a core) |
| Peak memory | 124 MiB |
| Background CPU before the run | 6% |

- **The risk rules cost almost nothing:** tracking and all six rules together take 0.014 ms per frame
  (median), against 43 ms for inference.
- **Without Stage 0 the box still has headroom:** about a third of one core, close to the S5 decode-all
  row (38.4%, another session, so not directly comparable).
- The drive has no labelled events (Nexar negatives), so the 10 risk events say nothing about recall.
  Only `closing_fast` raises the risk; its highest value, 0.267, is above the lowest few thresholds
  of the tune grid, so a low threshold would upload a little of this drive.

## S6 gate (M2): the same drive in real time, with the tracker (2026-12-04)

Same input, box and command as the S5 gate below, Stage 0 on, with the final tracker in the
detector thread. Raw summary: `gate-s6-2026-12-04.jsonl`. **Passed:**

| | Stage 0 on, tracker on |
|---|---|
| Wall time for 616.6 s of media | 616.6 s |
| Recording lag p99 / max | 4.6 / 339 ms |
| GOPs decoded / skipped for overrun | 217 of 626 / 0 |
| Frames offered → detected (dropped) | 1,071 → 1,066 (5, 0.5%) |
| Inference p50 / p90 / p99 | 65 / 118 / 269 ms |
| Tracking p50 / p99 / max | 0.012 / 0.105 / 4.1 ms |
| End-to-end (capture → tracks) p50 / p99 | 1,066 / 1,313 ms |
| Tracks started / confirmed | 469 / 319 |
| CPU time (user + sys) | 108.4 s (17.6% of a core) |
| Peak memory | 121 MiB |
| Background CPU before the run | 3% |

**A first S6 gate run failed and doesn't count.** It dropped 94 of 1,061 frames, skipped 2 GOPs and
the recording lag reached 1.13 s (exit 3), with inference p99 954 ms. During it I ran C++ builds and
test suites on the same machine, not pinned away from the container's CPU, so the run measured
that contention (docs/BUGS.md #38). Tracking itself took 0.016 ms median in that run too. The rerun
above had nothing else running. Its raw summary was overwritten by the rerun; the figures here
were read from its output in the same session.

## S5 gate: a 10-minute drive in real time on one CPU (2026-12-04)

**Input.** `drive10m.mp4`: 17 Nexar *tune* negatives (no events) joined with stream copy. 616.6 s,
1280×720, 30 fps, 1 s GOPs, 18,498 frames. Only clips with exactly 30/1 fps and a 1/15360 time base
were used (docs/BUGS.md #28). It is a synthetic drive, labelled as such. It measures load, not recall.

**Box.** `winnow-edge` image, `docker run --cpus=1 --cpuset-cpus=2 --memory=1g --network none`, on
a laptop (i5-1235U under WSL 2, Docker 29.8.0). Model: `models/winnow_yolo11n_int8.onnx`, 1 ORT thread,
detector offered 5 frames per second. Raw summaries: `gate-2026-12-04.jsonl`.

**Gate:** plays in real time and logs fps, latency and drops. "Real time" here means the reader
(recording) is never more than 1 s behind the replay clock. **Passed** with the three-thread pipeline,
Stage 0 on and off, run back to back:

| | Stage 0 on | Stage 0 off (decode all) |
|---|---|---|
| Wall time for 616.6 s of media | 616.6 s | 617.4 s |
| Recording lag p99 / max | 3.7 / 525 ms | 3.5 / 331 ms |
| GOPs decoded | 217 of 626 (34.7%) | 626 of 626 |
| GOPs skipped for overrun | 0 | 0 |
| Frames offered → detected (dropped) | 1,071 → 1,061 (10, 0.9%) | 3,083 → 3,082 (1, 0.03%) |
| Detection rate | 1.72 frames/s | 5.00 frames/s |
| Decode per GOP p50 / p99 | 142 / 721 ms | 140 / 419 ms |
| Inference p50 / p90 / p99 | 48 / 106 / 310 ms | 48 / 97 / 192 ms |
| End-to-end (capture → boxes) p50 / p99 | 1,049 / 1,427 ms | 1,049 / 1,214 ms |
| CPU time (user + sys) | 92.1 s (14.9% of a core) | 236.7 s (38.4% of a core) |
| Peak memory | 122 MiB | 123 MiB |
| Background CPU before the run | 3% | 7% |

- **Stage 0 cut CPU by 61%** in this session (92.1 vs 236.7 s), by decoding 6,431 of 18,498 frames.
  On these event-free clips it decoded mostly because of its `max_skip` rule (200 GOPs), plus
  warm-up (5) and activity (12). Whether its skips cost recall is measured by the recall-vs-bytes
  evaluation, not here.
- **End-to-end latency is about 1 s by design.** A GOP's frames are known only when the GOP is
  complete, so each frame is handed to the detector one GOP after capture (`README.md`, Release delay).
  Inference itself takes about 50 ms.
- **The rare long stalls look like the host, not the work.** Inference p50 is 48 ms, but the worst frames
  took 0.3–1.2 s, which points to the host pausing the container (WSL can't see Windows host load). Absolute
  times are laptop numbers that drift between sessions (docs/BUGS.md #26); figures to quote will come
  from the cloud VM (S10). Compare only rows taken in the same session.

### First attempt: two threads (kept for the record)

The first gate runs used two threads: the reader also decoded. Both completed (wall time 616.6 and
617.5 s) but failed the gate: the reader fell up to 1.14 s behind with Stage 0 and 2.03 s without,
because a slow GOP decode held up packet reading. In a car that would delay recording itself. Fix:
decoding moved to its own thread behind a 2-GOP drop-oldest queue (docs/BUGS.md #30). These runs
were in a different session (inference p50 67 ms rather than 48), so their CPU and latency figures
can't be compared with the table above. They are in `gate-2026-12-04.jsonl` as `"pipeline":"two-thread"`.

### Reproduce

```
docker build -t winnow-edge edge
docker run --rm --network none --cpus=1 --cpuset-cpus=2 --memory=1g -v <dir>:/data winnow-edge replay \
  --video /data/drive10m.mp4 --model /models/winnow_yolo11n_int8.onnx --detect-fps 5 --log /data/gate.jsonl
# add --no-stage0 for the decode-all row
```
