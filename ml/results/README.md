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

Laptop: Intel i5-1235U, WSL2. Docker `--cpus=N --cpuset-cpus` pinned, threads = N. 200 frames of a 1280×720 Nexar clip, letterboxed to 640. 3 interleaved rounds; p50 is the median over rounds, and range is min–max over rounds. Raw data: `bench-2026-12-04.jsonl`.

| Model | CPUs | p50 ms | range | p90 ms | fps (p50) |
|---|---|---|---|---|---|
| ONNX fp32 | 1 | 102.5 | 102.1–110.1 | 119.9 | 9.8 |
| ONNX INT8 | 1 | **51.9** | 50.0–53.0 | 64.2 | **19.3** |
| ONNX fp32 | 2 | 75.7 | 70.8–76.9 | 98.0 | 13.2 |
| ONNX INT8 | 2 | **38.3** | 37.7–38.6 | 48.2 | **26.1** |

- **INT8 is 2.0× faster** at both 1 and 2 CPUs, at a cost of −7.2% mAP50.
- Thread spin-waiting (ORT default, rows above) differs from no-spin by at most 8% (full table in the jsonl). Default kept.
- **Provisional: busy machine.** Another workload ran throughout (load average 1.3–1.8 before each run, over the 1.5 flag). Ranges stayed within 8%, but absolute times may be slightly high. Rerun on an idle machine before quoting externally.
- These rows were timed with the MinMax INT8 file. The deployed Percentile INT8 has an identical graph (1,111 nodes, same op sequence) and measured 52.8–53.6 ms p50 at 1 CPU in a direct check (MinMax 50.7–50.8 ms in the same check), within the range above.

### Choosing the calibration method, with `reduce_range` (current)
Same protocol: 2,000 held-out train images, disjoint from calibration. CPU: Intel Xeon @ 2.20 GHz, no VNNI. fp32 on this set: 0.633 mAP50.

| Calibration | mAP50 on selection set | Gap to fp32 |
|---|---|---|
| MinMax | 0.602 | 0.031 |
| Entropy | 0.599 | 0.034 |
| **Percentile (99.999)** | **0.614** | **0.019** |

Percentile was chosen again. On full val, scored once: **0.491 mAP50 / 0.306 mAP50-95**. Model: `winnow_yolo11n_int8_rr_percentile.onnx` (SHA-256 `1b1a422e4e1aba86…`).
