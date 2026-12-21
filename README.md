# Winnow

**Dashcam AI that decides which seconds of video are worth sending.**

Winnow runs a small 8-bit object detector and tracker on the vehicle, cuts short clips where the scene
looks risky (closing fast, cut-ins, pedestrians in the path), and uploads them within a daily byte
budget. In the cloud, a larger model checks each clip, and a fleet dashboard lets you search and
review them. It is judged by one curve: the share of real safety events captured against the share of
video bytes uploaded, against simple baselines, under a protocol written before any result
([`eval/SPEC.md`](eval/SPEC.md)).

**Live demo: [winnow-kohl.vercel.app](https://winnow-kohl.vercel.app)**, read-only, with 30 blurred
Nexar clips. The free API host sleeps when idle; until it wakes (about a minute) the dashboard shows
the same snapshot in demo mode. Uploads need the full stack: `make demo` below.

**Video: [a 97-second captioned walkthrough](https://huggingface.co/datasets/vmreality/winnow-benchmark/resolve/main/video/walkthrough.mp4)**
of the dashboard in demo mode: the inbox, a confirmed clip with its boxes and report, search and the map,
and the evaluation.

**Dataset: [vmreality/winnow-benchmark](https://huggingface.co/datasets/vmreality/winnow-benchmark)**:
the splits, event windows, synthetic drives, every result and the demo snapshot.

## The result

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="eval/results/figures/nexar-test-dark.png">
  <img alt="Recall of safety events against share of bytes uploaded on the Nexar test split: Winnow above random windows and frame differencing up to 10% of bytes." src="eval/results/figures/nexar-test-light.png">
</picture>

On the **Nexar test split** (1,041 real dashcam clips, 525 events; run once and logged in
[`eval/results/TEST_RUNS.md`](eval/results/TEST_RUNS.md)):

| Share of bytes uploaded | Winnow | Frame differencing | Random windows |
|---|---|---|---|
| 5% | **15.2%** of events [13.0, 16.3] | 4.2% [2.6, 5.9] | 8.1% |
| 10% | **20.6%** [17.2, 24.0] | 10.3% [7.6, 12.8] | 16.1% |

Brackets: 95% bootstrap intervals over videos. Random is the mean of 100 seeds.

On **synthetic continuous drives** (the same test clips laid end to end, 1 or 4 events an hour),
Winnow keeps about **21% of events at 5% of bytes**, against 3% for frame differencing and 5% for
random windows.

**Limits, stated with the numbers** (full discussion in
[`eval/results/NOTES.md`](eval/results/NOTES.md) and [`docs/EVALUATION.md`](docs/EVALUATION.md)):
- **The edge alone is a filter, not an alarm.** At the 5% point it sends about **50 false clips per
  8 h vehicle-day**. Held to 5 false alarms a day, it catches 6% of events. The cloud verifier is
  meant to sit behind it.
- **Synthetic is not real.** The drives are built from short clips, and every drive of a split reuses
  the same 5.4 h of event-free video. The false-alarm rate rests on little footage, and the intervals
  over drives are too narrow.
- **Nexar is event-dense.** About half its clips contain an event, far more than real driving.
- **Not measured:** no footage of our own and no public set with accelerometer data, so there is no
  accelerometer baseline. DoTA was dropped because its download links are dead. There are no
  per-event-type results yet.

### Other numbers

| What | Result | Source |
|---|---|---|
| Detector fine-tuning on Indian roads (IDD val, 7 shared classes) | mAP50 **0.295 → 0.490**; two-wheelers 0.328 → 0.619 | [`ml/results/README.md`](ml/results/README.md) |
| Cost of 8-bit quantization | **1.5 points** of mAP50; 3.3 MB against 10.7 MB | [`ml/results/README.md`](ml/results/README.md) |
| Detector speed on one core | **5 fps, 0 frames dropped** in real time with clipping and blur; inference p50 53 ms (one x86 laptop core in a container, a stand-in for a vehicle box) | [`edge/results/README.md`](edge/results/README.md) |
| Upload scheduler over a real network trace | M4 passed on a **public 5G trace** (UCC); 74.4 of 83.9 MB used | [`eval/results/m4-run4.json`](eval/results/m4-run4.json) |

## How it works

```
 vehicle (C++)                                       cloud (Go)                   browser (Angular)
 ┌──────────────────────────────────────┐            ┌────────────────────────┐   ┌────────────────┐
 │ decode → YOLO11n int8 → tracker      │  resumable │ ingest: uploads, clips,│   │ inbox, search, │
 │   → risk rules → clip + blur faces   │──uploads──▶│ search, alerts (SSE)   │◀──│ map, clip view,│
 │   and plates → upload within budget  │    (tus)   │ verifier: YOLO11m on   │   │ evaluation     │
 └──────────────────────────────────────┘            │ each clip, same rules  │   └────────────────┘
                                                     │ Postgres + PostGIS, S3 │
                                                     └────────────────────────┘
```

- **Edge** ([`edge/`](edge)): FFmpeg decoding, ONNX Runtime for the detector, and the rest written
  for this project: Kalman filter, Hungarian matching and tracker, risk rules, the ring buffer and
  keyframe-aligned clipping, the blur, and the upload scheduler.
- **Models** ([`ml/`](ml)): YOLO11n (edge) and YOLO11m (verifier), COCO-pretrained and fine-tuned on
  IDD. Faces and plates are found with published third-party models, only to blur them.
- **Ingest and verifier** ([`ingest/`](ingest)): resumable uploads to S3, clip metadata in Postgres
  and PostGIS, and a verifier that replays each clip through the edge's own code with the larger
  detector.
- **Dashboard** ([`web/`](web)): the inbox with live alerts, faceted search (event, object class,
  time of day, verdict) with a map, the clip view with detections drawn over the video, and the
  evaluation page.
- **Evaluation** ([`eval/`](eval)): the frozen spec and splits, the scorer, the baselines and the
  curves.

## Run it

**The demo stack** needs Docker, make, curl and sha256sum. It downloads the demo snapshot from the
dataset, checks every file's hash, and starts Postgres, S3, the ingest service and the dashboard:

```bash
make demo        # http://localhost:8090
make demo-down
```

**Build and test everything** needs Docker, CMake ≥ 3.25, a C++20 compiler, Go, Node 24 and
[uv](https://docs.astral.sh/uv/):

```bash
make test        # builds and tests every part, then starts the local development stack
make stack-down
```

## Reproduce the curve

The Nexar clips come from Hugging Face
([`empiricearth/nexar_collision_prediction`](https://huggingface.co/datasets/empiricearth/nexar_collision_prediction),
gated: accept its licence). The split is fixed in [`eval/splits/nexar.csv`](eval/splits/nexar.csv).
From `eval/`, with `LIST.txt` listing the clip files and `META` the dataset's metadata folder:

```bash
# 0. A release build of the edge
cmake -S ../edge -B ../edge/build-rel -DCMAKE_BUILD_TYPE=Release && cmake --build ../edge/build-rel -j
# 1. Reference encoding, bytes per second and the frame-differencing signal, per clip
uv run python -m winnow_eval.prepare --dataset nexar --videos LIST.txt --ref-dir REF --out-dir DERIVED
# 2. Replay every clip of a split through the edge binary (one log per clip)
uv run python -m winnow_eval.run_edge --dataset nexar --split tune --ref REF --out LOGS \
    --edge ../edge/build-rel/winnow_edge --model ../edge/models/winnow_yolo11n_int8.onnx
# 3. Score every method and draw the curve
uv run python -m winnow_eval.run_curve --dataset nexar --split tune --meta META --derived DERIVED \
    --winnow-logs LOGS --edge ../edge/build-rel/winnow_edge
```

Use `--dataset nexar-cont1` or `nexar-cont4` in step 3 for the synthetic drives. Each module's
docstring has the full options. Our test numbers were produced once, at the commits recorded in
each result file.

## Documents

[`docs/PLAN.md`](docs/PLAN.md) (plan and decisions) ·
[`eval/SPEC.md`](eval/SPEC.md) (evaluation protocol) ·
[`docs/EVALUATION.md`](docs/EVALUATION.md) (full evaluation) ·
[`docs/RELEASE.md`](docs/RELEASE.md) (deployment and release) ·
[`docs/BUGS.md`](docs/BUGS.md) (every bug and wrong claim, with its fix and test) ·
[`docs/DATA_LICENCES.md`](docs/DATA_LICENCES.md)

## Licence

Code: AGPL-3.0 (see `LICENSE`). Third-party datasets keep their own terms: see
[`docs/DATA_LICENCES.md`](docs/DATA_LICENCES.md). Demo clips © Nexar, used under the Nexar Open Data
License, with faces and plates blurred.
