"""Kaggle job (CPU): export trained weights to ONNX, quantize to INT8, score both on IDD val on CPU.

Inputs (kernel sources): the training kernel (for last.pt) and the IDD conversion kernel.
Env: WINNOW_CALIB (default 500) calibration images, WINNOW_CALIB_METHOD (minmax|percentile|entropy).
Output: /kaggle/working/winnow_yolo11n.onnx, winnow_yolo11n_int8.onnx, eval-*.json, export.json
"""

import json
import os
import random
import shutil
import sys
from pathlib import Path

from common import find_dataset, log
from detector_eval import IMGSZ, run
from winnow_ml.quantize import quantize

OUT = Path(os.environ.get("WINNOW_OUT", "/kaggle/working"))
SEED = 0


def main() -> int:
    from ultralytics import YOLO

    weights = sorted(Path("/kaggle/input").rglob("last.pt"))
    if len(weights) != 1:
        raise SystemExit(f"expected one last.pt, found {weights}")
    log(f"weights {weights[0]}")
    # Export writes next to the weights, and inputs are read-only: work on a copy.
    work = Path("/tmp/export")
    work.mkdir(parents=True, exist_ok=True)
    local = work / "last.pt"
    shutil.copy(weights[0], local)
    onnx_tmp = Path(YOLO(str(local)).export(format="onnx", imgsz=IMGSZ, opset=17, simplify=True,
                                                   dynamic=False, device="cpu"))
    fp32 = OUT / "winnow_yolo11n.onnx"
    shutil.copy(onnx_tmp, fp32)

    ds = find_dataset()
    pool = sorted((ds / "images" / "train").glob("*.jpg"))
    n = int(os.environ.get("WINNOW_CALIB", "500"))
    calib = random.Random(SEED).sample(pool, n)
    method = os.environ.get("WINNOW_CALIB_METHOD", "minmax")
    int8 = OUT / "winnow_yolo11n_int8.onnx"
    log(f"quantizing with {n} train images, method {method}")
    quantize(fp32, int8, calib, size=IMGSZ, method=method)
    sizes = {"fp32_mb": fp32.stat().st_size / 1e6, "int8_mb": int8.stat().st_size / 1e6}
    log(f"sizes {sizes}")

    results = {}
    for tag, path in (("onnx-fp32", fp32), ("onnx-int8", int8)):
        log(f"scoring {tag} on CPU")
        r = run(str(path), tag, device="cpu")
        results[tag] = {"map50": r["map50"], "map50_95": r["map50_95"],
                        "per_class_ap50": {k: v["ap50"] for k, v in r["per_class"].items()}}
    summary = {"weights": str(weights[0]), "calibration": {"images": n, "seed": SEED, "method": method},
               **sizes, "results": results}
    (OUT / "export.json").write_text(json.dumps(summary, indent=1))
    log("SUMMARY " + json.dumps(summary))
    return 0


if __name__ == "__main__":
    sys.exit(main())
