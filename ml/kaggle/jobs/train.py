"""Kaggle job: fine-tune a COCO-pretrained YOLO11 on converted IDD.

Env: WINNOW_SMOKE=1 for a minutes-long pipeline check (2% of data, 1 epoch);
     WINNOW_HOURS = training time budget (Ultralytics schedules the LR to fit it);
     WINNOW_BASE = starting weights (default yolo11n.pt: the edge detector, S3; yolo11m.pt: the
     verifier, S11); WINNOW_BATCH_PER_GPU (default 32; 16 for yolo11m on a 16 GB T4);
     WINNOW_EPOCHS = a fixed number of epochs instead of the time budget (Colab: a session can end
     at any time, and an epoch count resumes exactly where a time budget would restart its clock);
     WINNOW_VAL=0 to validate only after the last epoch; WINNOW_RESUME = a last.pt to resume from if
     it exists (Colab, on Drive); WINNOW_WORKERS (default 4).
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
    base = os.environ.get("WINNOW_BASE", "yolo11n.pt")
    per_gpu = int(os.environ.get("WINNOW_BATCH_PER_GPU", "32"))
    log(f"base {base}, batch {per_gpu} per GPU")
    resume = os.environ.get("WINNOW_RESUME")
    if resume and Path(resume).exists():
        log(f"resuming from {resume}")
        YOLO(resume).train(resume=True)
        log("done")
        return 0
    args = dict(data=str(data), imgsz=640, batch=per_gpu * gpus, device=list(range(gpus)) if gpus > 1 else 0,
                workers=int(os.environ.get("WINNOW_WORKERS", "4")), seed=SEED, deterministic=False,
                project=str(OUT), name="run", exist_ok=True, patience=0, plots=True,
                val=os.environ.get("WINNOW_VAL", "1") != "0")
    if smoke:
        args.update(epochs=1, fraction=0.02, device=0, batch=per_gpu)
    elif os.environ.get("WINNOW_EPOCHS"):
        args.update(epochs=int(os.environ["WINNOW_EPOCHS"]))
    else:
        args.update(epochs=300, time=float(os.environ.get("WINNOW_HOURS", "9")))
    log(f"train args {json.dumps(args)}")
    YOLO(base).train(**args)
    log("done")
    return 0


if __name__ == "__main__":
    sys.exit(main())
