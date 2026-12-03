# Winnow: project brief (condensed from the original description, 2026-12-03)

Dashcam AI that decides which seconds of video are worth sending. A small vision model runs on the
vehicle, only clips that matter are uploaded, and a larger cloud model checks them.
**One headline metric:** share of real safety events captured vs share of video bytes uploaded.

Winnow replaces Autopsy in the first three portfolio projects (Autopsy moves later).
**No external AI service.** Every model is fine-tuned and run in our own code (keeps it distinct from InForce).

## Problem
- MoRTH: 1,77,175 road deaths in 2024; two-wheeler riders 46.2% (ThePrint).
- 1080p at ~4 Mbps = ~1.8 GB/h, ~14 GB per 8 h shift, on slow, metered, often-absent cellular.
- Accelerometer-triggered dashcams catch crashes after the fact; miss near-misses, tailgating, cut-ins.
- Western-trained detectors rarely see autorickshaws, cattle, weaving two-wheelers.

## What it does
- Vehicle: real-time detection + tracking, risk flags (fast closing, cut-in, pedestrian in path,
  wrong-way), 20 s pre-event ring buffer.
- Privacy: faces and plates blurred on device before upload.
- Bandwidth budget per vehicle per day; best clips first; queue the rest for signal.
- Cloud: larger model re-checks; false alarms become training data; thresholds pushed back.
- Fleet manager: event inbox, clip player with detection overlays, map, search by vehicle type,
  event, place, time of day.

## Pipeline
1. Video in: recorded footage replayed at real speed; FFmpeg C libs read H.264.
2. Stage 0 (no decode): compressed frame size + vehicle speed to skip decoding. Measure it. Read Reducto (SIGCOMM 2020) first.
3. Stage 1: compact pretrained detector fine-tuned on Indian images, ONNX, INT8, C++ runtime, a few fps.
4. Tracking: Kalman + Hungarian, written by hand in C++.
5. Risk rules: TTC from box growth; lane position + direction for cut-in / wrong-way; per-event score.
6. Clip cutter: 20 s ring buffer of compressed video, keyframe-aligned cuts.
7. Upload scheduler: online knapsack; chunked resumable uploads; severity jumps queue.
8. Cloud ingest (Go): idempotent chunked uploads, S3-compatible storage (the brief said MinIO; it was archived in 2025, so Winnow uses SeaweedFS), PostgreSQL.
9. Verifier: larger self-run detector, batch on free GPU; confirmed -> alert; rejected -> hard examples.
10. Search + reports: structured facts from tracks; template-filled incident reports (only state what tracks show).
11. Dashboard: Angular + TypeScript (Netradyne JD names Angular); canvas overlays, map, eval charts.

## Evaluation
- Headline: recall of safety events vs % bytes uploaded. Captured = an uploaded clip covers the annotated window.
- Baselines on same chart: upload everything; random sample of equal size; frame differencing; accelerometer jolt (own footage).
- External ground truth: Nexar (1,500 clips, half collision/near-miss, event time marked; gated, ~31 GB,
  licence forbids re-identification); DoTA (4,677 clips, when/where/what anomaly).
- India gap: detector before/after fine-tuning. IDD (IIIT-H, ~10k images, 34 classes, free registration);
  DriveIndia (IIT-H, 66,986 images, 24 classes, YOLO format: CONFIRM RELEASED); UVH-26 (IISc, 26,646
  pole-camera images, 14 Indian vehicle classes: CHECK LICENCE + DOWNLOAD).
- Edge: fps, per-frame latency, model size, INT8 accuracy loss, on a dashcam-class CPU budget. Pi/phone stretch.
- Ops: event-to-alert time; false alarms per vehicle per day.

## Hard parts
Real-time with graceful frame skipping; rare events (recall at fixed false-alarm rate); monocular TTC
noise (measure Kalman benefit); domain shift (night, rain, glare); keyframe-only cuts within a memory
budget; unreliable networks (resume, no duplicates, priority); hysteresis state machines for events.

## Milestones
| M | Build | Done when |
|---|---|---|
| M0 | 15-20 h own footage with GPS, accel, network logs; event windows labelled | Labelled, blurred India test set + real network trace |
| M1 | Datasets, baseline detector, India-gap | Table of accuracy before/after Indian fine-tune |
| M2 | C++ runtime: FFmpeg decode, INT8 ONNX, tracker | Real time in a CPU-limited container |
| M3 | Risk rules, ring buffer, keyframe clipping, on-device blur | Clips play and include the lead-up |
| M4 | Scheduler, ingest, verifier, feedback loop | Replayed video -> cloud under byte budget over real network trace |
| M5 | Dashboard, search, incident reports | 2-min demo: near-miss caught, uploaded, verified, found by search |
| M6 | Curve vs all baselines incl. accelerometer; phone run stretch | Curve + released benchmark in README, reproducible |

## Uniqueness extras (target 9+/10)
1. Own Indian dashcam dataset (15-20 h; day/night/rain/highway/old city), event windows labelled, blurred, released with licence.
2. Log GPS speed, accelerometer, mobile upload speed during filming.
3. Replay real network traces in scheduler tests.
4. India-specific events: wrong-side driving, animals on carriageway, two-wheeler weaving; reported separately.
5. Stretch: phone in a real vehicle in heat; fps/battery/temperature over an hour; thermal frame-rate controller.
6. Interview 2-3 fleet owners; set event priorities from them; quote in README.
7. Release the benchmark: clips, labels, scoring script.
Safety: film only as a passenger, camera fixed, driver's permission, camera faces the road.

## Constraints from the user
- Training on **Google Colab** (Kaggle as backup); **everything freely deployable**.
- Frontend must show real design skill; design plugins/skills to be added (user's or suggested).
- Finish in **15-16 shifts**.
- Free deploy targets: Oracle Always Free Arm VM (ingest + Postgres), Cloudflare R2 (10 GB free, free egress),
  GitHub Pages (dashboard). Supabase only if needed (pauses after a week). Keep one-command local setup
  and a recorded demo video as fallback.
- Fallbacks if time is tight: ingest in Java (reuse Driftline), dashboard in React (reuse InForce). Prefer Go + Angular.

## Target JDs
Lead: Netradyne, Qualcomm, AI-infra startup. Strong: Google, Uber. Supports: D. E. Shaw, Goldman Sachs,
Visa, MongoDB, Flipkart, Trilogy.

## Resume bullet templates
- Edge-to-cloud dashcam system, INT8 detector + tracker in C++ in real time; captured [X]% of annotated
  collisions/near-misses uploading [Y]% of bytes, vs [Z]% for frame differencing at the same budget.
- Collected and released an [N]-hour Indian dashcam dataset with near-misses, GPS, accel, network traces;
  beat the accelerometer trigger by [K] recall points.
- Fine-tuned for Indian roads: two-wheelers/autorickshaws [A] -> [B] mAP; quantization cost [C] points at [D] fps.
- Budget-aware upload scheduler on real network traces, resumable chunked uploads, cloud verifier feeding
  false alarms back to training, dashboard for review and search.
