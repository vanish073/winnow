"""Grid search of the C++ tracker's settings on KITTI *tune* sequences (never on test sequences).

Re-runs only the tracker (`winnow_edge track`) on the detections saved in replay logs, so every
setting sees exactly the same detections. Each tune sequence is scored on one class, and the
objective, fixed before searching, is the mean over those of mean(MOTA, IDF1):
  0004 -> Car (eval/splits/kitti_tracking.csv), 0017 -> Pedestrian (kitti_tracking_tune2.csv).
"""

from __future__ import annotations

import argparse
import itertools
import json
import subprocess
import tempfile
from pathlib import Path

from winnow_eval.mot import evaluate, read_kitti_labels, read_tracks_csv

GRID = {
    "--family-nms": [0.7, 0.5],
    "--people-nms": [1.1, 0.7, 0.6, 0.5],
    "--center-gate": [0, 0.75, 1.0, 1.5],
    "--report": ["detection", "filtered"],
    "--min-hits": [2, 3],
    "--max-misses": [5, 10],
}


def score(m: dict) -> float:
    return (m["mota"] + m["idf1"]) / 2


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--bin", type=Path, required=True, help="winnow_edge binary")
    ap.add_argument("--seq", action="append", required=True,
                    help="LOG:LABELS:FRAMES:CLASS for one tune sequence (repeatable)")
    ap.add_argument("--out", type=Path, required=True)
    a = ap.parse_args(argv)
    seqs = []
    for s in a.seq:
        log, labels, frames, cls = s.rsplit(":", 3)
        seqs.append((Path(log), read_kitti_labels(Path(labels)), int(frames), cls, Path(labels).stem))
    rows = []
    with tempfile.TemporaryDirectory() as tmp:
        csv_path = Path(tmp) / "tracks.csv"
        for values in itertools.product(*GRID.values()):
            params = dict(zip(GRID, values))
            per_seq = {}
            for log, gt, frames, cls, name in seqs:
                cmd = [str(a.bin), "track", "--log", str(log), "--tracks-out", str(csv_path)]
                for k, v in params.items():
                    cmd += [k, str(v)]
                subprocess.run(cmd, check=True, capture_output=True)
                per_seq[f"{name}/{cls}"] = evaluate(gt, read_tracks_csv(csv_path), range(frames), cls)
            obj = sum(score(m) for m in per_seq.values()) / len(per_seq)
            rows.append({"params": params, "objective": obj, "results": per_seq})
    rows.sort(key=lambda r: -r["objective"])
    a.out.write_text(json.dumps({"grid": GRID, "results": rows}, indent=1) + "\n")
    for r in rows[:8]:
        parts = "  ".join(f"{k} MOTA {m['mota']:.3f} IDF1 {m['idf1']:.3f} IDSW {m['num_switches']}"
                          for k, m in r["results"].items())
        print(f"{r['objective']:.3f}  {parts}  {r['params']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
