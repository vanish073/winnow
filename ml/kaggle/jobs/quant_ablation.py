"""Kaggle job (CPU): choose the INT8 calibration method without touching IDD val.

Selection set: 2,000 seeded-random train images disjoint from the 500 calibration images.
For each method, the gap to fp32 is measured on that set. The method with the smallest mAP50 gap
is then scored once on full val. All variants use reduce_range (saturation-safe, BUGS.md #25). The model has trained on these images, so absolute numbers are
inflated; only the fp32-to-INT8 gap is compared.
"""

import json
import os
import random
import resource
import sys
from pathlib import Path

import onnx

from common import find_dataset, log
from detector_eval import IMGSZ, run
from winnow_ml.quantize import head_exclusions, quantize

OUT = Path(os.environ.get("WINNOW_OUT", "/kaggle/working"))
SEED = 0
METHODS = ("minmax", "percentile", "entropy")


def main() -> int:
    fp32s = sorted(Path("/kaggle/input").rglob("winnow_yolo11n.onnx"))
    if len(fp32s) != 1:
        raise SystemExit(f"expected one fp32 ONNX, found {fp32s}")
    fp32 = fp32s[0]
    ds = find_dataset()
    pool = sorted((ds / "images" / "train").glob("*.jpg"))
    rng = random.Random(SEED)
    calib = rng.sample(pool, 500)          # same draw as export_int8 (same seed, same pool)
    rest = sorted(set(pool) - set(calib))
    select = [p.stem for p in random.Random(SEED + 1).sample(rest, 2000)]
    exclude = head_exclusions(onnx.load(str(fp32)))
    log(f"fp32 {fp32}; calibration 500, selection 2000 (disjoint); {len(exclude)} float nodes; "
        f"CPU {next(l for l in open('/proc/cpuinfo') if l.startswith('model name')).split(':')[1].strip()}, "
        f"VNNI {'vnni' in open('/proc/cpuinfo').read()}")

    ref = run(str(fp32), "sel-fp32", device="cpu", split="train", stems=select)
    table = {"fp32": {"map50": ref["map50"], "map50_95": ref["map50_95"]}}
    for m in METHODS:
        path = OUT / f"int8_{m}.onnx"
        quantize(fp32, path, calib, size=IMGSZ, exclude_nodes=exclude, method=m)
        r = run(str(path), f"sel-{m}", device="cpu", split="train", stems=select)
        table[m] = {"map50": r["map50"], "map50_95": r["map50_95"], "gap50": ref["map50"] - r["map50"]}
        peak_gb = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss / 1e6
        log(f"selection {m}: {json.dumps(table[m])}; peak RSS so far {peak_gb:.1f} GB")
    best = min(METHODS, key=lambda m: table[m]["gap50"])
    log(f"chosen on the selection set: {best}")
    final = run(str(OUT / f"int8_{best}.onnx"), f"val-int8-{best}", device="cpu")
    summary = {"selection": table, "chosen": best,
               "val": {"map50": final["map50"], "map50_95": final["map50_95"],
                       "per_class_ap50": {k: v["ap50"] for k, v in final["per_class"].items()}}}
    (OUT / "quant_ablation.json").write_text(json.dumps(summary, indent=1))
    log("SUMMARY " + json.dumps(summary))
    return 0


if __name__ == "__main__":
    sys.exit(main())
