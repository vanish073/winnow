# Winnow: build plan (16 shifts)

Assumption: one shift is about 6-7 focused hours, so 16 shifts is about 100 h. The original brief
estimated 7 weeks x 15 h = 105 h.

**Scope change (2026-12-03): own footage (M0) is a future goal, not part of these 16 shifts.** What replaces it is in section 2.

## 0. Design decisions (fixed before coding, so they do not change halfway)

| # | Decision | Why |
|---|---|---|
| D1 | **Freeze the evaluation spec first** (`eval/SPEC.md` + scoring script + unit tests) before building any part of the system. | Every later number depends on it. Changing the definition of "captured" later quietly breaks earlier results. |
| D2 | **Tune on one split, report on another.** Nexar/DoTA/own footage each get a fixed `tune` / `test` split, saved as a file and checked by hash. | If thresholds are tuned on the same clips the curve reports, the result looks good but doesn't hold up. |
| D3 | **Label blind**: any footage we label ourselves (IDD drives now, own footage later) is labelled before Winnow is run on it. A friend labels ~10% of it; report agreement (Cohen's kappa). | Labels made after seeing Winnow's output are biased toward Winnow. |
| D4 | **Nexar/DoTA are event-dense** (Nexar about 50% positive clips). The bytes axis is only realistic on continuous driving: a public continuous Indian drive set (section 2), and later own footage. Report each dataset separately and say which is which. | Real driving has rare events, and the curve's meaning depends on that. |
| D5 | **Re-encode test footage to a fixed GOP (1 s, H.264 High, 4 Mbps)** to mimic a dashcam encoder. Phone video has a variable GOP. | Stage 0 and clipping both work per GOP. You can't skip decoding a P-frame and then decode the next one; decoding has to restart at a keyframe. |
| D6 | **Cutting does not re-encode, but blurring has to.** Clips are cut by GOP from the ring buffer (remux only). Then *only the selected clips* are decoded, blurred (faces + plates) and re-encoded at low priority. The bytes metric counts the re-encoded size. | The brief says both "no re-encoding" and "blur before upload". Changing pixels requires an encode, so this is how the two fit together. |
| D7 | **Detector: Ultralytics YOLO11n** (fine-tune on Colab), INT8 via ONNX Runtime `quantize_static` with calibration. Repo licence AGPL-3.0 to match. Fallback if a permissive licence is required: YOLOX-nano (Apache-2.0). | Fastest route to a working fine-tune. Licence stated up front. |
| D8 | **Verifier: YOLO11m/l + re-tracking, on CPU on the VM** for the live path (a few clips a day is fine on CPU). Colab/Kaggle GPU only for batch re-scoring and re-training. | Colab can't be a live service. Otherwise event-to-alert time would be measured in hours. |
| D9 | **Frame dropping: latest frame wins.** A one-slot mailbox between decoder and detector, so frames are never queued. Report the drop rate. | This is the "skip gracefully, don't queue" requirement. |
| D10 | **Edge-budget honesty:** `docker --cpus=1 --memory=1g` on x86 is a *proxy*, not a dashcam. Label it that way. Do one real run on the Android phone (ONNX Runtime) if time allows. | An x86 core is several times faster than a Cortex-A53. |
| D11 | **Uploads: tus-style protocol** (upload id = hash of clip, chunk offset, checksum per chunk). PUTs are idempotent and the server reports the offset. | Resuming after a dead zone works without creating duplicates. |
| D12 | **Scheduler: value-density threshold with budget pacing** (online knapsack: admit if score/bytes >= a threshold that adapts to budget remaining and time left), plus a severity lane that skips the queue. | Simple, can be proved within budget, and compared against an offline optimal knapsack as an upper bound. |
| D13 | **Decided at S10 (2026-12-07): Plan B** (risk table below): Go ingest on Render free (Docker), Postgres + PostGIS on Neon free, clips on Cloudflare R2, verifier as a batch job on Colab/Kaggle, dashboard on Vercel. Because Render's disk is ephemeral, open uploads keep their chunks in S3 and their offsets in Postgres, never on the service's disk. Free-tier terms are rechecked at S15. *Original plan, not used:* Oracle Always Free Arm VM runs Go ingest + PostgreSQL 18/PostGIS 3.7 (own multi-arch image: the upstream PostGIS image is amd64-only) + SeaweedFS S3 (on the free 200 GB block volume; replaces MinIO, whose community edition was archived in 2025) + verifier, all in Docker. **Caddy** handles automatic Let's Encrypt HTTPS on a free **DuckDNS** subdomain. **Vercel** (Hobby) serves the dashboard: SPA rewrites for Angular routes and a preview deploy per PR. GitHub Pages is the fallback. Cloudflare R2 is optional. | GitHub Pages is HTTPS, and browsers block calls from it to an HTTP backend. A stable Cloudflare Tunnel needs a paid domain, and quick tunnels change URL on restart. DuckDNS + Caddy costs nothing and keeps the same URL. The same S3 code runs locally and in the cloud. |
| D17 | **Storage: never download a dataset whole, and never keep video bigger than the reference encoding.** Bulky data lives in `WINNOW_DATA=/mnt/d/winnow-data` (NTFS on D:, about 169 GB free, and space comes back immediately on delete). Training sets are built **in a cloud notebook** straight from the source (subset → resize to 640 px JPEG → YOLO labels) and saved as **private Kaggle Datasets**, which attach instantly to Kaggle notebooks and download quickly into Colab. Large raw downloads never touch the laptop. IDD and Nexar must never be published. Own footage: record at about 8 Mbps (Open Camera), re-encode each ride to the reference encoding, verify, then delete the raw. | C: is 96% full. The WSL virtual disk grows but doesn't shrink on delete, so bulky data stays outside it. Drive is 15 GB (shared with Gmail), so it only keeps a copy of checkpoints. |
| D18 | **Detector classes and partial labels.** Nine classes (`ml/classes.yaml`): pedestrian, rider, car, bus, truck, two_wheeler, bicycle, autorickshaw, animal. IDD Detection is the main source. UVH-26 and FGVD label vehicles only, so before training their images get pseudo-labels for pedestrian/rider/animal from a large COCO model (confidence ≥ 0.5). Adding them is an ablation (IDD alone vs IDD + UVH), kept only if it helps on IDD val. Zero-shot COCO is compared on merged `human` (pedestrian + rider); autorickshaw is reported as "not in COCO". | Unlabelled people in vehicle-only datasets would teach the model that people are background. |
| D16 | **Edge persistence: SQLite** (upload queue, chunk offsets, budget ledger, threshold version). **Cloud job queue: Postgres** (`FOR UPDATE SKIP LOCKED`); no Redis. **Live alerts: Server-Sent Events** from Go. | The queue survives reboots and dead zones. Fewer services means it fits on one free VM. |
| D14 | **The dashboard has a demo mode** that loads a bundled snapshot (JSON + a few blurred clips) when the API can't be reached. | The recruiter link keeps working even if the VM is reclaimed. |
| D15 | **Monorepo:** `edge/` (C++20, CMake), `ingest/` (Go), `ml/` (Python, Colab notebooks), `eval/` (Python scoring + baselines), `web/` (Angular), `infra/` (compose, tunnel), `data/` (manifests only, never raw video in git). | |

## 1. Shift plan

| Shift | Build | Done-gate (must pass before moving on) |
|---|---|---|
| **S1** | Repo + CI (GitHub Actions: CMake/GoogleTest, `go test`, `ng test`, pytest). docker-compose (Postgres + PostGIS, SeaweedFS). Install Go + FFmpeg dev libs. Check licences: Nexar, IDD, DriveIndia (released?), UVH-26. Write `eval/SPEC.md`. | CI green on empty skeletons. SPEC reviewed. |
| **S2** | `eval/`: interval-coverage scorer, curve plotter, baselines (upload-all, random-equal-bytes, frame-diff). Nexar + DoTA loaders converted to one event-window format. Splits frozen (D2). | Scorer unit tests pass on hand-made cases. **First curve with 3 baselines exists.** |
| **S3** | Colab: zero-shot COCO YOLO11n on the IDD val set (class mapping documented). Start fine-tuning on IDD (+UVH-26 if the licence allows). Checkpoints to Drive. | Baseline mAP table, both overall and per class (two-wheeler, autorickshaw, animal). |
| **S4** | Finish fine-tuning, export ONNX, INT8 calibration. Measure mAP fp32 vs int8, and latency at `--cpus=1/2`. | **M1: India-gap table + quantization cost.** |
| **S5** | `edge/`: FFmpeg demux/decode (RAII wrappers), real-speed replay clock, Stage-0 packet-size + speed gate, ONNX Runtime C++ session, latest-frame mailbox (D9). | Plays a 10-min clip in real time in the CPU-limited container and logs fps/latency/drops. |
| **S6** | Kalman (constant-velocity, box-scale state) + Hungarian, written by hand. GoogleTest. Tracker MOTA/IDF1 on a short labelled sequence, compared with a Python reference. | **M2: real time in the CPU-limited container**, tracker metrics recorded. |
| **S7** | Risk rules: TTC from scale rate (with Kalman smoothing vs without), cut-in, wrong-way, pedestrian-in-path, India events (animal, weaving). Hysteresis state machines. Events written as JSON. | Winnow's own point on the Nexar/DoTA curve, on the *test* split. |
| **S8** | GOP ring buffer (fixed memory budget), keyframe cut + remux, blur and re-encode of selected clips (YuNet faces + plate detector). | **M3:** ffprobe validates every clip, each contains >= N s of lead-up, blur covers faces/plates in spot checks. |
| **S9** | Upload scheduler (D12) + chunked resumable client + network-trace replayer (own logs). | Simulated run: never over budget, severity jumps the queue, kill -9 mid-upload resumes without a duplicate. |
| **S10** | ~~First: create the Oracle Always Free Arm VM (or commit to Plan B).~~ Plan B chosen (D13). Go ingest: tus-style endpoints, S3 (SeaweedFS, R2 in Plan B), Postgres schema (events, tracks summary, clips, uploads). Idempotency tests. | Integration test: edge -> ingest over a replayed trace. |
| **S11** | Verifier worker (CPU), alert path, hard-example store, threshold config pushed back to the edge (versioned). One feedback iteration. | **M4:** end-to-end under a byte budget on a real trace; event-to-alert time measured. |
| **S12** | Web design system first (tokens, type, colour, dark mode), then event inbox + clip player with canvas overlays synced via `requestVideoFrameCallback`. | The player draws boxes in sync frame by frame (visual check with Playwright screenshots). |
| **S13** | MapLibre map, faceted search (Postgres), template incident reports, eval-charts page, demo mode (D14) using **Nexar clips with attribution** (its licence allows non-profit redistribution) or other openly licensed footage. Never IDD or DoTA clips. | **M5:** the 2-minute demo script runs start to finish. |
| **S14** | Full evaluation on public data: curves for Nexar, DoTA and the continuous Indian drive set (section 2), per-event-type results, false alarms per vehicle-day on the continuous set, edge numbers. **Carried from S11:** M4 rerun on the real commute trace and a quiet machine, in the same session as the edge numbers. All three S11 runs failed only the edge real-time check (`docs/VERIFIER.md`). The run 4 protocol is written before the run, and S16 is the fallback. | **M6 numbers fixed.** Resume brackets filled in. **M4** passes or its failure is reported. |
| **S15** | Deploy (D13), README with curve + reproduce command, dataset release (HF, licence, blurred), demo video. | A fresh clone runs `make demo` successfully. The public link works. |
| **S16** | Buffer: fixes, then the stretch goals (phone run, thermal controller) only if S1-S15 are done. | |

**Parallel track (outside shifts, optional, no camera):** run `tools/netlog/netlog.sh` on everyday
commutes for real Indian network traces. Have 2-3 fleet-owner conversations. Both are cheap and keep two
of the uniqueness points.

**Cut order if behind:** phone/thermal stretch -> UVH-26 -> verifier re-training loop (keep re-scoring) ->
map polish -> Go (fall back to Java/Driftline). **Never cut:** eval spec, baselines, C++ runtime.

## 2. Without own footage (until it returns as a future goal)

| Brief item that needed own footage | Replacement now | Decided in |
|---|---|---|
| Realistic event rarity for the bytes axis, and false alarms per vehicle-day | **Continuous Indian drives from IDD Multimodal** (front camera at 15 fps, GPS and OBD speed, per its release notes). We label event windows on a few hours of it with `eval/LABELLING.md` (blind, D3) and publish **the labels only**, referenced by frame. If it doesn't fit, use Nexar negatives concatenated into long drives with positives at a stated event rate, labelled as synthetic. | S2 (spec 1.1) |
| Indian-road events (wrong-side, animals, weaving) | Same IDD drive labels, plus the detector's India gap on IDD Detection. | S2 |
| Real network traces | `netlog.sh` on everyday commutes (no camera). Fallback: a published driving 4G/5G throughput trace, cited. | S9 |
| Accelerometer-trigger baseline | **Deferred** with own footage (Nexar and DoTA have no IMU). Stated as future work in the README. | — |
| Released dataset | Release **the benchmark**: labels for the public clips, splits, scoring script and the curve. | S15 |

Effect on uniqueness: the own dataset was the single strongest signal. Labelling Indian continuous drives,
real network traces and fleet-owner quotes keep most of it.

## 3. Free-tier risks and mitigations

| Risk | Mitigation | When |
|---|---|---|
| Oracle signup rejects the card | Use a Visa/Mastercard credit card, or a debit card with international + online payments turned on. The verification hold is refunded. | Before S10 |
| Oracle Arm "out of host capacity" | The home region is permanent, so choose it carefully. Try each availability domain, and start with 1 OCPU / 6 GB, then resize. Retry daily. Optional: upgrade to Pay-As-You-Go (Always Free shapes stay free) with a $1 budget alert. Fallback: run the backend locally for the demo. | Start trying at S1 so it's ready by S15 |
| Idle VM gets reclaimed | The scheduled verifier and nightly replay are real work and keep it busy. Nightly `pg_dump` and an S3 bucket sync go to a second store. `infra/bootstrap.sh` rebuilds a fresh VM in about 15 minutes. | S15 |
| Ports 80/443 closed on the VM | Open them in **both** the VCN security list **and** the image's iptables (Oracle Ubuntu images block them by default). | S15 |
| Colab disconnects / no GPU available | Copy the dataset to `/content` as a zip. Save `last.pt` to Drive every epoch and restart with `resume=True`. Keep runs under ~3 h. Pin package versions and set seeds. Use Kaggle as the second GPU pool. | S3-S4 |
| Oracle unobtainable (card or capacity) | **Chosen at S10.** **Plan B:** Go ingest on **Render** free (Docker), Postgres + PostGIS on **Neon** free, clips on **R2**, verifier runs as a batch job on Colab/Kaggle. Costs: about 1 min cold start after 15 min idle, and no live verifier. | Decide by S10 |
| Demo link dead when a recruiter opens it | The dashboard's demo mode (D14) bundles a snapshot inside the static dashboard build, with a visible banner. `make demo` runs the whole stack locally. A demo video is linked in the README. An hourly CI health check opens an issue if the API is down. | S13, S15 |

## 4. Frontend stack
- Angular (standalone components, signals) + Angular CDK (accessible headless primitives) + Tailwind v4.
- MapLibre GL + OpenFreeMap tiles (free, no API key).
- Charts: one consistent, accessible palette in light and dark; the recall-vs-bytes curve is the hero chart.
- Visual checks: Playwright screenshots of overlays, layout and dark mode.
