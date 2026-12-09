# Detector results (IDD Detection val, 10,225 images, 114,733 boxes)

Scored by `winnow_ml/evaluate.py` (pycocotools) for every model. Pedestrian and rider are merged
into `human` for all models, because a COCO model can't separate them. Classes a model can't
produce are excluded from its mean, not scored 0. Input 640 px, conf 0.001, max 300 detections.

| Model | Classes scored | mAP50 | mAP50-95 | human | car | bus | truck | two_wheeler | bicycle | animal | autorickshaw |
|---|---|---|---|---|---|---|---|---|---|---|---|
| YOLO11n COCO, zero-shot (2026-12-03) | 7 | 0.295 | 0.188 | 0.350 | 0.498 | 0.398 | 0.212 | 0.328 | 0.148 | 0.133 | not in COCO |
| YOLO11n fine-tuned on IDD, `last.pt` (2026-12-04), same 7 classes | 7 | 0.490 | 0.313 | 0.514 | 0.623 | 0.625 | 0.566 | 0.619 | 0.289 | 0.194 | (0.621) |
| YOLO11n fine-tuned on IDD, `last.pt`, all classes | 8 | 0.506 | 0.329 | 0.514 | 0.623 | 0.625 | 0.566 | 0.619 | 0.289 | 0.194 | 0.621 |

Per-class figures are AP50. Instances: human 42,596, car 24,843, two_wheeler 25,489, autorickshaw 7,782, truck 7,078, bus 4,916, animal 1,460, bicycle 569.

Fine-tuning: 144 epochs in a fixed 9 h budget on 2x T4 (Kaggle), ultralytics 8.4.226, imgsz 640, batch 64, seed 0, IDD train only (31,569 images). Like-for-like gain on the 7 shared classes: mAP50 0.295 -> 0.490 (1.66x). The largest relative gains are truck (2.7x), bicycle (2.0x) and two_wheeler (1.9x). Autorickshaw goes from undetectable to AP50 0.621. Bicycle and animal stay weakest in absolute terms (AP50 0.289 and 0.194; 2,573 and 4,764 training boxes).

Notes:
- Fine-tuned models are reported with `last.pt` (end of a fixed time budget), not `best.pt`. `best.pt` is chosen by IDD val score, and IDD test has no public labels, so reporting it on val would be optimistic.
- Ultralytics' own validation counts 114,730 boxes because it drops 3 exact duplicates. The table uses this evaluator's count (114,733).

## Quantization cost (S4): same fine-tuned `last.pt`, ONNX Runtime CPU, full IDD val

> **Superseded INT8 rows (marked †).** They were scored on Kaggle's Intel Xeon @ 2.20 GHz, which has AVX2 but no VNNI. There, ORT's U8S8 kernels saturate, so those numbers include hardware-dependent error (BUGS.md #25). The deployed configuration now uses `reduce_range` and is re-scored below.

| Model | Size | mAP50 | mAP50-95 | human | car | bus | truck | two_wheeler | bicycle | autorickshaw | animal |
|---|---|---|---|---|---|---|---|---|---|---|---|
| PyTorch fp16 (GPU, reference) | not measured | 0.506 | 0.329 | 0.514 | 0.623 | 0.625 | 0.566 | 0.619 | 0.289 | 0.621 | 0.194 |
| ONNX fp32 | 10.7 MB | 0.506 | 0.330 | 0.515 | 0.622 | 0.625 | 0.566 | 0.619 | 0.292 | 0.621 | 0.189 |
| ONNX INT8, everything quantized | 3.2 MB | **0.000** | 0.000 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| † ONNX INT8, decode kept float (MinMax, 500 train images) | 3.3 MB | 0.457 | 0.281 | 0.474 | 0.575 | 0.595 | 0.498 | 0.575 | 0.241 | 0.581 | 0.115 |
| † ONNX INT8, decode kept float (Percentile; was deployed) | 3.3 MB | **0.470** | 0.294 | 0.483 | 0.588 | 0.610 | 0.516 | 0.587 | 0.258 | 0.591 | 0.123 |
| **ONNX INT8, decode float, `reduce_range`, Percentile (deployed)** | 3.3 MB | **0.491** | **0.306** | 0.496 | 0.604 | 0.621 | 0.551 | 0.595 | 0.278 | 0.604 | 0.180 |

- The ONNX export is faithful: fp32 matches PyTorch to 0.0001 mAP50.
- Naive INT8 collapses completely. The output tensor joins pixel-scale boxes and 0–1 scores under one scale (BUGS.md #21).
- † With the decode in float but without `reduce_range`, INT8 lost 0.050 mAP50 (−9.8%) on a CPU without VNNI. Part of that was kernel saturation, not quantization.
- **Deployed: INT8 with `reduce_range` and Percentile calibration costs 0.015 mAP50 (−3.0%) and 0.024 mAP50-95 (−7.3%).** It was scored on a CPU without VNNI (Kaggle Xeon @ 2.20 GHz), the worst case. With `reduce_range` there's no saturation, so the result holds on CPUs with VNNI too. Animal (−5%) and bicycle (−5%) lose most.

### † Choosing the calibration method without using val (first run, saturating CPU)
Selection set: 2,000 seeded-random IDD train images, disjoint from the 500 calibration images. The model has trained on them, so absolute values are inflated. Only the gap to fp32 (0.633 mAP50 on this set) is compared:

| Calibration | mAP50 on selection set | Gap to fp32 |
|---|---|---|
| MinMax | 0.578 | 0.055 |
| Entropy | 0.579 | 0.054 |
| **Percentile (99.999)** | **0.596** | **0.037** |

Percentile was chosen and then scored once on full val: 0.470 mAP50. That costs 0.036 (−7.2%) against fp32, versus −9.8% for MinMax. MinMax's selection gap with our chunked calibration (0.054802) matches the earlier unchunked run to every digit, which confirms the chunking fix at full scale (BUGS.md #24). Peak memory was 5.4 GB.

## Latency (S4): ONNX Runtime 1.32.0, CPU, model forward only (letterbox and NMS excluded)

Laptop: Intel i5-1235U (2 performance + 8 efficiency cores, AVX-VNNI), WSL2, Docker `--cpus=N --cpuset-cpus`, threads = N. 200 frames of a 1280×720 Nexar clip letterboxed to 640, 3 interleaved rounds. Raw data: `bench-2026-12-04.jsonl` (session 1), `bench-2026-12-04-deployed.jsonl` (session 2).

**Read the speed-up, not the absolute times.** On this laptop the same file measured 50–53 ms in one session and 61–72 ms in another, with low background CPU inside WSL. Windows host state (power, thermal, host apps) isn't visible from WSL. Ratios measured within one session are stable:

| Session | CPUs | fp32 p50 ms | INT8 p50 ms | INT8 speed-up |
|---|---|---|---|---|
| 1 (INT8 MinMax file) | 1 | 102.5 (102.1–110.1) | 51.9 (50.0–53.0) | 2.0× |
| 1 | 2 | 75.7 (70.8–76.9) | 38.3 (37.7–38.6) | 2.0× |
| 2 (**deployed** INT8, reduce_range) | 1 | 103.0 (101.4–114.0) | 58.2 (57.5–61.4) | 1.8× |
| 2 | 2 | 88.8 (70.7–115.5) | 50.9 (40.0–54.1) | 1.7× |

(ORT default spin-waiting; ranges are min–max over rounds.)

- **INT8 is 1.7–2.0× faster than fp32**, for −3.0% mAP50.
- **`reduce_range` costs no speed.** An interleaved A/B at 1 CPU (3 rounds: MinMax INT8, Percentile INT8, reduce_range Percentile INT8) gave overlapping ranges: 61–72, 64–77 and 61–76 ms.
- **Absolute budget for edge design:** deployed INT8 at 1 CPU took 50–76 ms per frame across sessions (13–20 fps). The edge pipeline is designed for ≤10 fps detection with a latest-frame mailbox (D9), which leaves headroom.
- Both sessions were flagged busy by the first version of the flag, which used the load average and so counted the benchmark's own containers (BUGS.md #26). It now records background CPU from `/proc/stat` before each run. A controlled rerun on the cloud VM (S10) will give absolute numbers to quote.

### Choosing the calibration method, with `reduce_range` (current)
Same protocol: 2,000 held-out train images, disjoint from calibration. CPU: Intel Xeon @ 2.20 GHz, no VNNI. fp32 on this set: 0.633 mAP50.

| Calibration | mAP50 on selection set | Gap to fp32 |
|---|---|---|
| MinMax | 0.602 | 0.031 |
| Entropy | 0.599 | 0.034 |
| **Percentile (99.999)** | **0.614** | **0.019** |

Percentile was chosen again. On full val, scored once: **0.491 mAP50 / 0.306 mAP50-95**. Model: `winnow_yolo11n_int8_rr_percentile.onnx` (SHA-256 `1b1a422e4e1aba86…`).

## Verifier detector (S11): YOLO11m, same recipe, full IDD val

The cloud verifier (`docs/VERIFIER.md`) runs a larger detector in fp32 on a server CPU. Recipe as the edge
model's (S3): COCO-pretrained `yolo11m.pt`, IDD train, 640 px, seed 0, 9 h time budget on 2× T4 (Kaggle),
batch 16 per GPU (32 for YOLO11n), `last.pt` reported. It reached 53 epochs. Export as in S4 (opset 17,
static 640, decode in the graph). Scored once, with the same evaluator:

| Model | Size | mAP50 | mAP50-95 | human | car | bus | truck | two_wheeler | bicycle | autorickshaw | animal |
|---|---|---|---|---|---|---|---|---|---|---|---|
| YOLO11m PyTorch fp16 (GPU, reference) | not measured | 0.605 | 0.403 | 0.603 | 0.692 | 0.711 | 0.660 | 0.690 | 0.470 | 0.706 | 0.306 |
| **YOLO11m ONNX fp32 (verifier)** | 80.5 MB | **0.606** | **0.405** | 0.604 | 0.692 | 0.711 | 0.660 | 0.692 | 0.473 | 0.706 | 0.308 |
| YOLO11n ONNX fp32 (S4, for comparison) | 10.7 MB | 0.506 | 0.330 | 0.515 | 0.622 | 0.625 | 0.566 | 0.619 | 0.292 | 0.621 | 0.189 |
| YOLO11n ONNX INT8 (edge, deployed) | 3.3 MB | 0.491 | 0.306 | 0.496 | 0.604 | 0.621 | 0.551 | 0.595 | 0.278 | 0.604 | 0.180 |

- The verifier is +0.115 mAP50 over the edge model (+23%), with the largest gains on the rare classes
  (animal +0.128, bicycle +0.195).
- The export is faithful: ONNX fp32 is within 0.001 mAP50 of PyTorch (fp16 on GPU, so not bit-identical).
- Cost, not benchmarked: in one `winnow_edge replay` of a 21 s clip on one unpinned thread of the
  i5-1235U it took 1.1 s per frame (p50 of 105 frames), against 50-76 ms for the edge INT8 model in
  the S4 benchmark. The verifier therefore runs with 4 threads.
- Model: `winnow_yolo11m.onnx`, SHA-256 `2dc42afb5659af40230a3a31aa9a52c44d38d374f3491c8d3a08dacb3e2a77a9`
  (not committed: 80 MB; rebuilt by `ml/kaggle/jobs/train.py` with `WINNOW_BASE=yolo11m.pt
  WINNOW_BATCH_PER_GPU=16` and `export_fp32.py`).
