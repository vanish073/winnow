"""Kaggle job: fine-tune YOLO11n on converted IDD.

Env: WINNOW_SMOKE=1 for a minutes-long pipeline check (2% of data, 1 epoch);
     WINNOW_HOURS = training time budget (Ultralytics schedules the LR to fit it).
Output: /kaggle/working/run/ (weights/best.pt, last.pt, results.csv, args.yaml).
"""

import json
import os
import shutil
import sys
import time
from pathlib import Path

from common import find_dataset, log, writable_data_yaml

OUT = Path(os.environ.get("WINNOW_OUT", "/kaggle/working"))
SEED = 0


def main() -> int:
    import torch
    from ultralytics import YOLO

    smoke = os.environ.get("WINNOW_SMOKE") == "1"
    mounted = find_dataset()
    # Mounted inputs read at about 1 MB/s and are read-only (no label cache): train from local disk.
    ds = Path(os.environ.get("WINNOW_LOCAL", "/tmp/idd640"))
    if not (ds / "data.yaml").exists():
        t0 = time.time()
        shutil.copytree(mounted, ds, dirs_exist_ok=True)
        log(f"copied dataset to {ds} in {time.time() - t0:.0f} s")
    data = writable_data_yaml(ds, OUT / "cfg")
    gpus = torch.cuda.device_count()
    log(f"dataset {ds}; GPUs {gpus}; smoke={smoke}")
    if gpus == 0:
        raise SystemExit("no GPU: refusing to train on CPU")
    args = dict(data=str(data), imgsz=640, batch=32 * gpus, device=list(range(gpus)) if gpus > 1 else 0,
                workers=4, seed=SEED, deterministic=False, project=str(OUT), name="run", exist_ok=True,
                patience=0, plots=True, val=True)
    if smoke:
        args.update(epochs=1, fraction=0.02, device=0, batch=32)
    else:
        args.update(epochs=300, time=float(os.environ.get("WINNOW_HOURS", "9")))
    log(f"train args {json.dumps(args)}")
    YOLO("yolo11n.pt").train(**args)
    log("done")
    return 0


if __name__ == "__main__":
    sys.exit(main())
