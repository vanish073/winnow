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

| Model | Size | mAP50 | mAP50-95 | human | car | bus | truck | two_wheeler | bicycle | autorickshaw | animal |
|---|---|---|---|---|---|---|---|---|---|---|---|
| PyTorch fp16 (GPU, reference) | not measured | 0.506 | 0.329 | 0.514 | 0.623 | 0.625 | 0.566 | 0.619 | 0.289 | 0.621 | 0.194 |
| ONNX fp32 | 10.7 MB | 0.506 | 0.330 | 0.515 | 0.622 | 0.625 | 0.566 | 0.619 | 0.292 | 0.621 | 0.189 |
| ONNX INT8, everything quantized | 3.2 MB | **0.000** | 0.000 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| ONNX INT8, decode kept float (MinMax, 500 train images) | 3.3 MB | 0.457 | 0.281 | 0.474 | 0.575 | 0.595 | 0.498 | 0.575 | 0.241 | 0.581 | 0.115 |
| **ONNX INT8, decode kept float (Percentile, chosen; deployed)** | 3.3 MB | **0.470** | 0.294 | 0.483 | 0.588 | 0.610 | 0.516 | 0.587 | 0.258 | 0.591 | 0.123 |

- The ONNX export is faithful: fp32 matches PyTorch to 0.0001 mAP50.
- Naive INT8 collapses completely. The output tensor joins pixel-scale boxes and 0–1 scores under one scale (BUGS.md #21).
- With the decode in float, INT8 costs 0.050 mAP50 (−9.8% relative) and 0.049 mAP50-95 (−15%). Animal (−39%) and bicycle (−17%) lose most: rare classes with low-confidence detections are hit hardest.

### Choosing the calibration method without using val
Selection set: 2,000 seeded-random IDD train images, disjoint from the 500 calibration images. The model has trained on them, so absolute values are inflated. Only the gap to fp32 (0.633 mAP50 on this set) is compared:

| Calibration | mAP50 on selection set | Gap to fp32 |
|---|---|---|
| MinMax | 0.578 | 0.055 |
| Entropy | 0.579 | 0.054 |
| **Percentile (99.999)** | **0.596** | **0.037** |

Percentile was chosen and then scored once on full val: 0.470 mAP50. That costs 0.036 (−7.2%) against fp32, versus −9.8% for MinMax. MinMax's selection gap with our chunked calibration (0.054802) matches the earlier unchunked run to every digit, which confirms the chunking fix at full scale (BUGS.md #24). Peak memory was 5.4 GB.
