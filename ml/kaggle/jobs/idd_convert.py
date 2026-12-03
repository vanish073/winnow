"""Kaggle job: download IDD Detection, check its labels, convert train/val to 640 px YOLO.

Runs on a CPU Kaggle machine (no GPU quota). Needs env IDD_URL (a pre-signed download link,
injected at push time and never committed). Output: /kaggle/working/idd640, private to the account
(IDD EULA: no redistribution).
"""

import json
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

from winnow_ml.classes import ClassMap, UnknownLabel
from winnow_ml.convert_voc import convert, survey_labels

WORK = Path(os.environ.get("WINNOW_WORK", "/tmp/idd"))
OUT = Path(os.environ.get("WINNOW_OUT", "/kaggle/working/idd640"))


def log(msg: str) -> None:
    print(f"[{time.strftime('%H:%M:%S')}] {msg}", flush=True)


def main() -> int:
    url = os.environ.get("IDD_URL")
    if not url:
        raise SystemExit("IDD_URL not set")
    WORK.mkdir(parents=True, exist_ok=True)
    archive = WORK / "idd-detection.tar.gz"

    log("downloading")
    subprocess.run(["curl", "-sS", "--fail", "--retry", "5", "-C", "-", "-o", str(archive), url], check=True)
    log(f"downloaded {archive.stat().st_size / 1e9:.2f} GB")

    log("extracting")
    subprocess.run(["tar", "-xzf", str(archive), "-C", str(WORK)], check=True)
    archive.unlink()
    roots = [p.parent for p in WORK.rglob("Annotations") if p.is_dir()]
    if len(roots) != 1:
        raise SystemExit(f"expected one Annotations folder, found {roots}")
    root = roots[0]
    log(f"dataset root: {root.relative_to(WORK)}; contents: {sorted(p.name for p in root.iterdir())}")

    log("surveying labels")
    names = survey_labels(root)
    log(f"label names: {dict(names.most_common())}")
    cmap = ClassMap("idd")
    unknown = []
    for n in names:
        try:
            cmap.lookup(n)
        except UnknownLabel:
            unknown.append(n)
    if unknown:
        raise SystemExit(f"labels not covered by classes.yaml: {unknown}. Fix the map, then rerun.")

    OUT.mkdir(parents=True, exist_ok=True)
    summary = {"label_survey": dict(names), "splits": {}}
    for split in ("train", "val"):
        split_file = root / f"{split}.txt"
        if not split_file.exists():
            raise SystemExit(f"missing {split_file}")
        log(f"converting {split}")
        summary["splits"][split] = convert(root, split_file, split, OUT, "idd", workers=os.cpu_count() or 4)
        log(f"{split}: {json.dumps(summary['splits'][split])}")

    (OUT / "data.yaml").write_text(
        "train: images/train\nval: images/val\nnames:\n"
        + "".join(f"  {i}: {n}\n" for i, n in enumerate(cmap.names))
    )
    (OUT / "summary.json").write_text(json.dumps(summary, indent=1))
    shutil.copy(Path(__file__).resolve().parents[2] / "classes.yaml", OUT / "classes.yaml")
    size = sum(p.stat().st_size for p in OUT.rglob("*") if p.is_file())
    log(f"done: {size / 1e9:.2f} GB in {OUT}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
