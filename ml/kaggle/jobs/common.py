"""Shared helpers for Kaggle jobs."""

import os
import shutil
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ULTRALYTICS = "ultralytics==8.4.226"
ONNXRUNTIME = "onnxruntime==1.32.0"   # same as ml/pyproject.toml and bench/Dockerfile


def log(msg: str) -> None:
    print(f"[{time.strftime('%H:%M:%S')}] {msg}", flush=True)


def find_dataset(name: str = "idd640") -> Path:
    """The converted dataset folder, wherever Kaggle mounted the source kernel's output."""
    base = Path(os.environ.get("WINNOW_INPUT", "/kaggle/input"))
    hits = sorted(p.parent for p in base.rglob("data.yaml") if p.parent.name == name)
    if len(hits) != 1:
        raise SystemExit(f"expected one {name}/data.yaml under {base}, found {hits}")
    return hits[0]


def writable_data_yaml(ds: Path, out: Path) -> Path:
    """data.yaml with an absolute `path`, written where the job can write."""
    out.mkdir(parents=True, exist_ok=True)
    text = (ds / "data.yaml").read_text()
    y = out / "data.yaml"
    y.write_text(f"path: {ds}\n" + text)
    return y


def local_split(ds: Path, split: str, dest: Path = Path("/tmp/idd640-local")) -> Path:
    """Copy one split (images + labels) to local disk with parallel reads; returns the new root.

    Mounted inputs are latency-bound (about 0.1 s per file read one at a time)."""
    files = [p for sub in ("images", "labels") for p in (ds / sub / split).iterdir()]
    for sub in ("images", "labels"):
        (dest / sub / split).mkdir(parents=True, exist_ok=True)
    todo = [p for p in files if not (dest / p.relative_to(ds)).exists()]
    t0 = time.time()
    with ThreadPoolExecutor(max_workers=32) as pool:
        list(pool.map(lambda p: shutil.copyfile(p, dest / p.relative_to(ds)), todo))
    shutil.copyfile(ds / "data.yaml", dest / "data.yaml")
    log(f"copied {len(todo)} files of {split} to {dest} in {time.time() - t0:.0f} s")
    return dest
