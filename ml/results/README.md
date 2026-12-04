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
