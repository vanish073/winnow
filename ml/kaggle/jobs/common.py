"""Shared helpers for Kaggle jobs."""

import os
import time
from pathlib import Path

ULTRALYTICS = "ultralytics==8.4.226"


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
