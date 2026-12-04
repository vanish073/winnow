# Detector results (IDD Detection val, 10,225 images, 114,733 boxes)

Scored by `winnow_ml/evaluate.py` (pycocotools) for every model. Pedestrian and rider are merged
into `human` for all models, because a COCO model can't separate them. Classes a model can't
produce are excluded from its mean, not scored 0. Input 640 px, conf 0.001, max 300 detections.

| Model | Classes scored | mAP50 | mAP50-95 | human | car | bus | truck | two_wheeler | bicycle | animal | autorickshaw |
|---|---|---|---|---|---|---|---|---|---|---|---|
| YOLO11n COCO, zero-shot (2026-12-03) | 7 | 0.295 | 0.188 | 0.350 | 0.498 | 0.398 | 0.212 | 0.328 | 0.148 | 0.133 | not in COCO |

Per-class figures are AP50. Instances: human 42,596, car 24,843, two_wheeler 25,489, autorickshaw 7,782, truck 7,078, bus 4,916, animal 1,460, bicycle 569.

Notes:
- Fine-tuned models are reported with `last.pt` (end of a fixed time budget), not `best.pt`. `best.pt` is chosen by IDD val score, and IDD test has no public labels, so reporting it on val would be optimistic.
- Ultralytics' own validation counts 114,730 boxes because it drops 3 exact duplicates. The table uses this evaluator's count (114,733).
