# winnow_yolo11n_int8.onnx

Vehicle-side detector for Winnow. **Non-commercial use only** (trained on IDD; see below).

| | |
|---|---|
| Architecture | Ultralytics YOLO11n (AGPL-3.0), 640×640 input, 9 classes |
| Classes | pedestrian, rider, car, bus, truck, two_wheeler, bicycle, autorickshaw, animal (`ml/classes.yaml`) |
| Training data | IDD Detection train split (31,569 images), fine-tuned from COCO weights, 144 epochs / 9 h, seed 0 |
| Format | ONNX, static INT8 (QDQ, U8S8, per-channel, `reduce_range`), Percentile calibration on 500 train images; detection-head decode kept in float |
| Accuracy | IDD val mAP50 0.491, mAP50-95 0.306 (fp32: 0.506 / 0.330). Details: `ml/results/README.md` |
| Runtime | ONNX Runtime 1.32.0 CPU. Accurate on x86 with or without VNNI (`reduce_range`) |
| SHA-256 | `1b1a422e4e1aba86c8df8b52a1d6bcf0fae5b58d0c9b7d8d21eed48bfc2ed1cd` |

## Licence and attribution

- The IDD Research Use Licence allows sharing trained models as abstract derivatives, for **non-commercial** use, with citation. Cite: G. Varma, A. Subramanian, A. Namboodiri, M. Chandraker, C. V. Jawahar, "IDD: A Dataset for Exploring Problems of Autonomous Navigation in Unconstrained Environments", WACV 2019.
- The architecture and base weights are Ultralytics YOLO11 under AGPL-3.0, which is why this repository is AGPL-3.0.
- Don't use this model to identify people or vehicles. Plates and faces are located only to blur them.
