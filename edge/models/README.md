# Models used by the edge runtime

| File | What for | Where it comes from | Licence |
|---|---|---|---|
| `winnow_yolo11n_int8.onnx` | vehicle and person detection (risk rules, two-wheeler and auto blur bands) | trained for Winnow: `MODEL_CARD.md` | non-commercial (IDD), AGPL-3.0 architecture |
| `face_detection_yunet_2023mar_dynamic.onnx` | faces to blur in uploaded clips | OpenCV Zoo YuNet 2023mar, input made dynamic by `make_yunet_dynamic.py` | MIT (`LICENSE-yunet`) |
| `yolo-v9-t-640-license-plates-end2end.onnx` (not in the repo) | plates to blur in uploaded clips | open-image-models release `assets`, downloaded by CMake at configure time and checked by SHA-256 | MIT (the repository's licence; the release files carry no separate one) |

**YuNet.** The published file has a fixed 640 x 640 input. `make_yunet_dynamic.py` checks the source
file's SHA-256 (`8f2383e4...`), makes the input height and width dynamic, and checks that the output at
640 x 640 is bit-identical to the original and that a 1280 x 736 input runs. Faces are detected on the
full-resolution frame, zero-padded to multiples of 32 (OpenCV's own `FaceDetectorYN` preprocessing).

**Plate model.** End-to-end YOLOv9-t (NMS inside the graph, `[n, 7]` output), 640 x 640 letterboxed
RGB in [0, 1] on grey 114. It runs on two square tiles of the frame's height, because one resize of a
1080p frame to 640 leaves typical plates too small to find (docs/BUGS.md #44). It finds car plates
well and two-wheeler front plates poorly (#45); the vehicle detector's two-wheeler and auto bands
cover those.

**Blur settings** were adjusted on IDD drives d0 and d1 and checked once on drive d2:
`../results/blur_spot_check.md`. Use these models only to find faces and plates so they can be blurred.
