"""Kaggle job: export the verifier's trained weights to ONNX fp32 and score it on IDD val (S11).

The verifier runs on a server CPU, not a dashcam, so it stays fp32 (docs/VERIFIER.md section 1). The
export options are the edge model's (S4: opset 17, 640 px, static shape, decode inside the graph), so
`winnow_edge` reads it the same way.

Inputs (kernel sources): the training kernel (for last.pt) and the IDD conversion kernel.
Env: WINNOW_NAME (default winnow_yolo11m) for the output file name; WINNOW_INPUT (default
/kaggle/input) where last.pt is searched; WINNOW_ONNX_DEVICE (default cpu; "0" scores the ONNX file
on the GPU with onnxruntime-gpu, as on Colab, whose 2 CPUs would take hours on IDD val).
Output: /kaggle/working/<name>.onnx, export.json (size, SHA-256, IDD val scores: PyTorch on GPU as the
reference and the ONNX file on CPU, the deployed form).
"""

import hashlib
import json
import os
import shutil
import sys
from pathlib import Path

from common import log
from detector_eval import IMGSZ, run

OUT = Path(os.environ.get("WINNOW_OUT", "/kaggle/working"))


def main() -> int:
    from ultralytics import YOLO

    name = os.environ.get("WINNOW_NAME", "winnow_yolo11m")
    weights = sorted(Path(os.environ.get("WINNOW_INPUT", "/kaggle/input")).rglob("last.pt"))
    if len(weights) != 1:
        raise SystemExit(f"expected one last.pt, found {weights}")
    log(f"weights {weights[0]}")
    work = Path("/tmp/export")  # export writes next to the weights, and inputs are read-only
    work.mkdir(parents=True, exist_ok=True)
    local = work / "last.pt"
    shutil.copy(weights[0], local)
    tmp = Path(YOLO(str(local)).export(format="onnx", imgsz=IMGSZ, opset=17, simplify=True, dynamic=False,
                                       device="cpu"))
    out = OUT / f"{name}.onnx"
    shutil.copy(tmp, out)
    sha = hashlib.sha256(out.read_bytes()).hexdigest()
    log(f"{out.name}: {out.stat().st_size / 1e6:.1f} MB, sha256 {sha}")

    results = {}
    onnx_dev = os.environ.get("WINNOW_ONNX_DEVICE", "cpu")
    for tag, which, device in [("pytorch-gpu", str(local), "0"),
                               ("onnx-fp32-" + ("cpu" if onnx_dev == "cpu" else "gpu"), str(out), onnx_dev)]:
        log(f"scoring {tag}")
        r = run(which, tag, device=device)
        results[tag] = {"map50": r["map50"], "map50_95": r["map50_95"],
                        "per_class_ap50": {k: v["ap50"] for k, v in r["per_class"].items()}}
    summary = {"weights": str(weights[0]), "file": out.name, "size_mb": out.stat().st_size / 1e6, "sha256": sha,
               "results": results}
    (OUT / "export.json").write_text(json.dumps(summary, indent=1))
    log("SUMMARY " + json.dumps(summary))
    return 0


if __name__ == "__main__":
    sys.exit(main())
