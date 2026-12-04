"""Write a winnow_edge replay log whose detections are the KITTI ground-truth boxes.

Running `winnow_edge track` on it measures the tracker alone: with perfect detections, every
remaining miss, false positive or identity switch is the tracker's doing. Car -> car and
Pedestrian -> pedestrian, score 0.9; other classes and DontCare regions are left out.
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path

from winnow_eval.mot import read_kitti_labels

NAMES = ["pedestrian", "rider", "car", "bus", "truck", "two_wheeler", "bicycle", "autorickshaw", "animal"]
KITTI_TO_WINNOW = {"Car": "car", "Pedestrian": "pedestrian"}


def write_oracle_log(labels: Path, out: Path, width: int, height: int, fps: float, frames: int) -> int:
    gt = read_kitti_labels(labels)
    boxes = 0
    with open(out, "w") as fh:
        fh.write(json.dumps({"type": "video", "width": width, "height": height, "fps": fps, "names": NAMES},
                            separators=(",", ":")) + "\n")
        for fr in range(frames):
            dets = [[KITTI_TO_WINNOW[o.cls], 0.9, *o.box] for o in gt.get(fr, []) if o.cls in KITTI_TO_WINNOW]
            boxes += len(dets)
            fh.write(json.dumps({"type": "det", "t": fr / fps, "infer_ms": 0, "boxes": dets, "tracks": []},
                                separators=(",", ":")) + "\n")
    return boxes


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--labels", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--width", type=int, required=True)
    ap.add_argument("--height", type=int, required=True)
    ap.add_argument("--fps", type=float, default=10.0)
    ap.add_argument("--frames", type=int, required=True)
    a = ap.parse_args(argv)
    n = write_oracle_log(a.labels, a.out, a.width, a.height, a.fps, a.frames)
    print(f"wrote {a.frames} frames, {n} boxes to {a.out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
