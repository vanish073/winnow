# Verifier, alerts, hard examples and edge config (S11)

Written on 2026-12-08 at the start of S11, before the code. Builds on `docs/INGEST.md` (S10).

## 1. The verifier

A finished clip is checked again in the cloud by a larger detector (PLAN D8). The worker is a Go
program (`ingest/cmd/verifier`). It takes a job from Postgres, downloads the clip from S3, and runs
`winnow_edge replay` on it with the **verifier model**, so tracking and risk rules are exactly the
edge's code. Only the detector changes.

- **Model:** YOLO11m fine-tuned on IDD train (`ml/kaggle/jobs/train.py`, `WINNOW_BASE=yolo11m.pt`, the
  same recipe and 9 h budget as the edge's YOLO11n), exported to ONNX **fp32**: the verifier is not
  short of CPU. Until it is trained, the edge's own fine-tuned YOLO11n in fp32 stands in. Every run
  records the model file's SHA-256.
- **Run:** `winnow_edge replay --speed 0 --detect-fps 5` over the whole clip (same sampling as the
  edge, so the only difference is the detector).
- **Score:** the highest frame risk in the clip. Replaying a clip is not frame-identical to the drive:
  the 5 fps sampling starts at the clip's first frame, and the edge in real time may have dropped
  frames. On marginal detections (a dark scene, scores near the detector's floor) the same model can
  score a clip far from the value the edge gave it; that is the verifier's job, not an error.
- **Verdict:** *confirmed* if the score is above the clip threshold of the edge config the clip was
  cut under (section 4), otherwise *rejected*. No verifier constant is tuned: the verifier confirms a
  clip when a better detector, through the same rules, also sees risk above the line that cut it.

**Jobs** (PLAN D16, no Redis): recording a clip (S10's finishing transaction) also inserts a row in
`verify_jobs`. A worker claims the next job with `FOR UPDATE SKIP LOCKED` and a 10-minute lease: a
job whose worker died is taken again when its lease runs out. Order: button clips first, then by edge
value, then oldest. A job that fails 3 times is marked failed and keeps its last error. Writing the
result (verification, alert, hard example, job done) is one transaction, so a crash at any point
leaves either nothing or everything, and the job is retried.

**Where it runs.** Locally and for M4: a process next to the stack, on CPU. Under Plan B there is no
always-on machine for it (Render's free instance has 0.1 CPU and 512 MB), so in deployment the same
program runs as a scheduled batch job (decided at S15). Event-to-alert time is measured with the live
local worker and labelled as such.

## 2. Alerts

Table `alerts`, one row per (clip, kind):

| Kind | Raised when |
|---|---|
| `driver` | a clip with the driver's button arrives (at recording, no verification needed) |
| `confirmed` | the verifier confirms a clip |

`GET /v1/alerts?after=<id>` lists alerts in id order; `GET /v1/alerts/stream` sends each new alert as
a Server-Sent Event (PLAN D16). The stream polls Postgres every 500 ms rather than using LISTEN/NOTIFY,
because Neon's connection pooler doesn't carry notifications.

## 3. Hard examples

Clips where the edge and the verifier disagree are kept for re-training (PLAN: "rejected -> hard
examples"):

| Reason | |
|---|---|
| `rejected` | the edge's risk cut the clip, the verifier did not confirm it (likely a false trigger) |
| `driver_unconfirmed` | the driver pressed the button, the verifier saw no risk (what the rules missed) |

Each gets a row in `hard_examples` and, in S3 at `hard/<clip id>.jsonl`, the verifier's detections for
every sampled frame (the `det` lines of its replay log: pseudo-labels from the larger model). The clip
itself is already in S3, blurred. Re-training on them is first on the plan's cut list; S11 stores them.

## 4. Edge config, versioned

Table `edge_configs` (version, body, reason, created). Version 1 is seeded by the migration with the
S7 operating point: `{"clip_threshold": 0.393624}`. `GET /v1/config` returns the latest
`{"version": n, "clip_threshold": x}`.

The edge keeps the configs it has fetched in its SQLite queue (table `config`, PLAN D16).
`winnow_edge config-sync --db Q --server URL` fetches the latest; the uploader does the same at the
start of each run. `replay --upload-db Q` uses the newest stored config's threshold unless
`--clip-threshold` is given, logs `{"type":"config",...}`, and puts `"config": n` in every clip's meta.
The server stores it with the clip, so each verdict uses the threshold the clip was cut under.

## 5. One feedback iteration

`winnowctl feedback --target 0.5 --min-clips 5` reads the verdicts of risk-cut clips (button-only
clips excluded) made under the latest config. For each candidate threshold t (the current one and every
such clip's value above it), precision(t) = confirmed / clips with value >= t.

- If precision at the current threshold is at least the target, nothing changes.
- Otherwise the new threshold is the smallest t with precision(t) >= 0.5 over at least 5 clips. It is
  published as the next version, with the numbers in `reason`.
- If no such t exists, nothing changes and it says so.

This can only raise the threshold: clips below it were never uploaded, so nothing is known about them.
The rule uses verdicts only, never labels. The target 0.5 and minimum 5 are fixed here, before any
run.

The iteration is run once, on a synthetic drive of Nexar **tune** clips with and without events
(`make_drive --kind mixed --minutes 30`: 48 clips alternating positive and negative, 25 events). Labels are used only afterwards, to report what the change did:
events captured and bytes queued, before and after.

## 6. S11 gate (M4)

From PLAN: **end-to-end under a byte budget on a real trace; event-to-alert time measured.**
Run on the local stack, everything at real speed:

- **Drive:** `drive-pos30m.mp4`: Nexar **tune** positives joined to at least 30 min
  (`make_drive --kind positive --minutes 30`), one labelled event per source clip. The 10-minute
  drive of S8 gives only about 4 risk clips, too few events to time.
- **Edge:** `winnow_edge replay --speed 1` on one pinned core (`taskset`; an x86 core is a **proxy**
  for a dashcam, PLAN D10), with clips, blur and the upload queue.
- **Uploader:** `--wait`, running the whole time with a day budget of **80 MiB**, through the trace
  replayer at speed 1. Why 80: in S8 the edge cut 41 MiB of blurred clips per 10 min of this kind of
  drive, so 30 min would need about 123 MiB; 80 MiB is about two thirds of that, so the budget binds.
  The severity reserve is set to 15% (12 MiB) instead of the default 10%: 10% of 80 MiB is 8 MiB,
  less than one blurred clip (10.4-11.0 MB in S8), so the reserve could never carry a severe clip
  (docs/BUGS.md #61; found in the 10-minute shakedown).
- **Driver:** presses the button 2 s after the end of labelled events 1, 16 and 31 (in drive order),
  so the driver path is timed even if the verifier confirms nothing. Chosen by position, before the
  run.
- **Ingest:** S3 + Postgres.
- **Verifier:** model `winnow_yolo11m.onnx` (SHA-256 `2dc42afb5659af40…`, IDD val mAP50 0.606 as ONNX
  fp32 on CPU). Run 1: cores 4-7, `-threads 4`. **Run 2 (changed after run 1 failed, before it ran):**
  core 11, `-threads 1`.

**Run 1 (2026-12-09) failed** `replay_real_time`: the edge fell 1.22 s behind (limit 1 s) and dropped
10.6% of frames. Every other check passed. The 19 decode overruns fall at drive time 234 s and
504-555 s; the verifier was busy from 225 to 345 s and from 492 to 670 s, and detections fell from 300
to about 145 a minute in that second window. With 4 threads the verifier took 108-177 s per clip under
load, no faster than one thread alone (140 s), while drawing power from the same 15 W package as the
edge's pinned core. In deployment the verifier is another machine, so this is a fault of the bench
(docs/BUGS.md #62). Run 2 gives the verifier one thread on core 11. It is run once and reported
whatever the outcome; run 1 stays in the results.

**Run 2 (2026-12-09) failed** `replay_real_time` too (max lag 1.50 s, 5.0% dropped, 4 overruns, 3 of
them while the verifier ran); every other check passed. It also exposed an edge bug: a blur backlog of
782 s outlived the clip history, and a severe clip was queued with value 0 (docs/BUGS.md #63, fixed).

**Run 3 (decided with the user after run 2, before it ran):** the verifier is not started until the
replay has exited, then works through the queue as a batch, which is how the deployed system runs it
(PLAN D13: a scheduled batch job). Everything else as run 2 (one thread, core 11), with the #63 fix.
The edge is then measured with only the ingest, the trace replayer and the uploader beside it.
Driver alerts stay live. A confirmed alert's time includes the wait until the batch starts; it is
reported as measured, with the wait as its own stage, and is not a live latency. Run once, reported
whatever the outcome.

**Run 3 (2026-12-09) failed** `replay_real_time` as well (max lag 2.58 s, 2.4% dropped, 9 overruns
within drive time 1494-1550 s, where inference ran 2-4× slower with no verifier running). Every other
check passed. M4 is not passed; results in `edge/results/README.md`.

**Run 4 (S14, decided with the user on 2026-12-09, before it ran):** run 3's protocol unchanged, on a
quiet machine: the laptop plugged in, other applications closed, Windows on best performance, and
nothing else started from this side during the run (`docs/EVALUATION.md` section 5). Still the UCC
proxy trace, so a pass is "M4 on a proxy trace". Run once, reported whatever the outcome.

**Run 4 (2026-12-09, 23:20 to 00:06) passed every check**, `replay_real_time` included (max lag 0.59 s,
0.3% dropped, no overruns). **M4 passes on a proxy trace.** The commute trace is the one condition left.
Results in `edge/results/README.md`.

Checks:

1. **Under budget:** the ledger and the bytes through the replayer never exceed the budget, and the
   scheduler refused at least one clip for lack of budget (so the budget actually binds).
2. **End to end:** every uploaded clip is verified, alerts and hard examples are consistent with the
   verdicts, and the clip meta carries config version 1.
3. **Event-to-alert:** for each labelled event whose whole window `[t_start, t_end]` lies inside one
   alerted clip (SPEC section 3's coverage, for one clip), the time from the event's `t_end` on the
   replay clock to the alert arriving on `/v1/alerts/stream`. The replay logs the wall time of its
   clock's start and of each queued clip. The report gives every value, n, p50 and p95, and splits
   each alert's time into: until the clip window closed, blurring, waiting and uploading, verifying,
   and until the stream delivered it. Driver alerts and confirmed alerts are reported separately.
   Events without an alert are counted, not timed. At least one event must be timed.
4. **Config push:** version 2 is published by hand (`winnowctl config-publish`, same threshold;
   the feedback iteration in section 5 runs on its own drive). `config-sync` brings it to a copy of
   the edge's queue, and a short replay started afterwards logs version 2 and tags its clip with it.

**Trace:** M4 needs a real trace: the user's `netlog.sh` commute. Until it is recorded, the gate runs
on the UCC 5G proxy (`B_2019.12.16_07.22.43`, 3 Mbit/s), reported as a trial, and M4 stays open.
The commute could not be recorded during S11 (2026-12-08). S11 therefore records the full gate with
the real verifier model on the proxy and reports it as **M4 on a proxy trace**. Its only gap is
"on a real trace", and that one condition stays open. When the trace exists, the same command with
`--trace <netlog.csv>` (no `--trace-is-proxy`) closes it; nothing else in this section changes.

Go tests (against the stack): a job claimed once by two workers; an expired lease retaken; three
failures make a job fail; a crash before the result transaction leaves no alert; a driver alert once
per clip; config versions in order; feedback on hand-made verdicts.
