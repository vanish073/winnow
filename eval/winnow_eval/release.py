"""Build the Hugging Face dataset folder (docs/RELEASE.md section 5).

    python -m winnow_eval.release --meta /mnt/d/winnow-data/nexar/meta \
        --demo /mnt/d/winnow-data/demo-m5-run4/snapshot --out /mnt/d/winnow-data/hf-release

Writes, from committed files and the Nexar metadata only:
    README.md            the dataset card (eval/release/CARD.md)
    LICENSE-NEXAR        Nexar's licence, verbatim (its redistribution condition)
    spec/SPEC.md         the evaluation spec the results were scored by
    splits/nexar.csv     clip id and split (the frozen split, eval/splits/nexar.csv)
    events/nexar.csv     the event window of every positive clip (SPEC section 2)
    drives/*.json        the synthetic continuous drives: rate, positives per drive, clip order
    results/*.json, *.md the curves (Nexar and the synthetic drives) and the test-run log
    figures/*.png        their figures
    demo/                the dashboard's demo snapshot (10 blurred Nexar tune clips), checked
                         against data/demo/SHA256SUMS
    video/walkthrough.mp4  with --video: the recorded demo walkthrough (web/e2e/demo.spec.ts,
                         WINNOW_RECORD), which shows the same clips
    SHA256SUMS           every file above
Nothing is written into an existing non-empty folder.
"""

from __future__ import annotations

import argparse
import csv
import hashlib
import json
import shutil
from pathlib import Path

from winnow_eval import nexar, splits

ROOT = Path(__file__).resolve().parents[2]
RESULTS = ("nexar-tune", "nexar-test", "nexar-cont1-tune", "nexar-cont1-test", "nexar-cont4-tune", "nexar-cont4-test")


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def event_rows(meta: Path, split_of: dict[str, str]) -> list[dict]:
    """One row per positive clip: its window [t_start, t_end] as the scorer uses it (SPEC section 2)."""
    _, events = nexar.load_train(meta)
    rows = [{"clip": e.video_id, "split": split_of[e.video_id], "t_start": e.t_start, "t_end": e.t_end} for e in events]
    return sorted(rows, key=lambda r: r["clip"])


def drive_file(result: dict) -> dict:
    m = result["meta"]
    d = m["drives"]
    return {
        "dataset": m["dataset"], "split": m["split"], "spec_version": m["spec_version"], "synthetic": True,
        "seed": 14, "rate_per_hour": d["rate_per_hour"], "positives_per_drive": d["positives_per_drive"],
        "negative_hours": d["negative_hours"], "positives_left_out": d["positives_left_out"],
        "achieved_events_per_hour": d["achieved_events_per_hour"], "drives": d["clips"],
    }


def build(meta: Path, demo: Path, out: Path, video: Path | None = None) -> list[str]:
    if out.exists() and any(out.iterdir()):
        raise SystemExit(f"{out} is not empty")
    out.mkdir(parents=True, exist_ok=True)
    split_of = splits.read_split_file(ROOT / "eval" / "splits" / "nexar.csv")

    shutil.copyfile(ROOT / "eval" / "release" / "CARD.md", out / "README.md")
    shutil.copyfile(meta / "LICENSE", out / "LICENSE-NEXAR")
    (out / "spec").mkdir()
    shutil.copyfile(ROOT / "eval" / "SPEC.md", out / "spec" / "SPEC.md")
    (out / "splits").mkdir()
    shutil.copyfile(ROOT / "eval" / "splits" / "nexar.csv", out / "splits" / "nexar.csv")

    (out / "events").mkdir()
    with (out / "events" / "nexar.csv").open("w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=["clip", "split", "t_start", "t_end"])
        w.writeheader()
        w.writerows(event_rows(meta, split_of))

    (out / "drives").mkdir()
    (out / "results").mkdir()
    (out / "figures").mkdir()
    for name in RESULTS:
        src = ROOT / "eval" / "results" / f"{name}.json"
        result = json.loads(src.read_text())
        shutil.copyfile(src, out / "results" / f"{name}.json")
        shutil.copyfile(src.with_suffix(".md"), out / "results" / f"{name}.md")
        for theme in ("light", "dark"):
            shutil.copyfile(ROOT / "eval" / "results" / "figures" / f"{name}-{theme}.png", out / "figures" / f"{name}-{theme}.png")
        if result["meta"].get("synthetic"):
            (out / "drives" / f"{name}.json").write_text(json.dumps(drive_file(result), indent=1) + "\n")
    shutil.copyfile(ROOT / "eval" / "results" / "TEST_RUNS.md", out / "results" / "TEST_RUNS.md")

    sums = [line.split(maxsplit=1) for line in (ROOT / "data" / "demo" / "SHA256SUMS").read_text().splitlines()]
    for want, rel in sums:
        dst = out / "demo" / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(demo / rel, dst)
        if sha256(dst) != want:
            raise SystemExit(f"demo/{rel} does not match data/demo/SHA256SUMS")

    if video is not None:
        (out / "video").mkdir()
        shutil.copyfile(video, out / "video" / "walkthrough.mp4")

    files = sorted(p.relative_to(out).as_posix() for p in out.rglob("*") if p.is_file())
    (out / "SHA256SUMS").write_text("".join(f"{sha256(out / f)}  {f}\n" for f in files))
    return files


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--meta", required=True, type=Path, help="Nexar metadata (train/{positive,negative}/metadata.csv, LICENSE)")
    ap.add_argument("--demo", required=True, type=Path, help="the demo snapshot (data/demo/SHA256SUMS)")
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("--video", type=Path, help="the recorded demo walkthrough (mp4)")
    a = ap.parse_args(argv)
    files = build(a.meta, a.demo, a.out, a.video)
    print(f"{len(files)} files in {a.out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
