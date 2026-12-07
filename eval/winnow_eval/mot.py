"""Tracker evaluation on KITTI Tracking labels: MOTA / IDF1 with py-motmetrics.

Follows the KITTI tracking devkit's conventions: boxes match at IoU >= 0.5; Car and Pedestrian are
scored separately; ground truth that is truncated, occluded beyond level 2, shorter than 25 px, of
the neighbouring class (Van for Car, Person_sitting for Pedestrian) or a DontCare region is ignored,
and a hypothesis that matches no scored object but overlaps an ignored one is dropped, not counted
as a false positive. This approximates the devkit; it is not the official KITTI (HOTA) evaluation.

With --log, also runs the Python reference tracker (winnow_eval.sort_ref, SORT written from the
paper) on the same detections, so the C++ tracker is compared with an independent implementation.
"""

from __future__ import annotations

import argparse
import csv
import json
from dataclasses import dataclass
from pathlib import Path

import numpy as np

IOU_MIN = 0.5
MIN_HEIGHT = 25.0
MAX_TRUNCATION = 0
MAX_OCCLUSION = 2
NEIGHBOUR = {"Car": "Van", "Pedestrian": "Person_sitting"}
WINNOW_TO_KITTI = {"car": "Car", "pedestrian": "Pedestrian"}


@dataclass(frozen=True)
class Obj:
    """A labelled object (track_id -1 for DontCare) or a hypothesis (truncation/occlusion 0)."""

    frame: int
    track_id: int
    cls: str
    box: tuple[float, float, float, float]
    truncation: int = 0
    occlusion: int = 0


def read_kitti_labels(path: Path) -> dict[int, list[Obj]]:
    """KITTI tracking label file: frame id type truncated occluded alpha x0 y0 x1 y1 ..."""
    out: dict[int, list[Obj]] = {}
    for line in Path(path).read_text().splitlines():
        f = line.split()
        if not f:
            continue
        o = Obj(int(f[0]), int(f[1]), f[2], tuple(float(v) for v in f[6:10]), int(float(f[3])), int(float(f[4])))
        out.setdefault(o.frame, []).append(o)
    return out


def read_tracks_csv(path: Path) -> dict[int, list[Obj]]:
    """winnow_edge --tracks-out CSV: frame,t,id,class,score,x0,y0,x1,y1 (winnow class names)."""
    out: dict[int, list[Obj]] = {}
    with open(path, newline="") as fh:
        for r in csv.DictReader(fh):
            cls = WINNOW_TO_KITTI.get(r["class"], r["class"])
            o = Obj(int(r["frame"]), int(r["id"]), cls, (float(r["x0"]), float(r["y0"]), float(r["x1"]), float(r["y1"])))
            out.setdefault(o.frame, []).append(o)
    return out


def iou(a, b) -> float:
    ix = max(0.0, min(a[2], b[2]) - max(a[0], b[0]))
    iy = max(0.0, min(a[3], b[3]) - max(a[1], b[1]))
    inter = ix * iy
    union = (a[2] - a[0]) * (a[3] - a[1]) + (b[2] - b[0]) * (b[3] - b[1]) - inter
    return inter / union if union > 0 else 0.0


def covered(hyp, region) -> float:
    """Fraction of the hypothesis box inside the region."""
    ix = max(0.0, min(hyp[2], region[2]) - max(hyp[0], region[0]))
    iy = max(0.0, min(hyp[3], region[3]) - max(hyp[1], region[1]))
    area = (hyp[2] - hyp[0]) * (hyp[3] - hyp[1])
    return ix * iy / area if area > 0 else 0.0


def split_gt(objs: list[Obj], cls: str) -> tuple[list[Obj], list[Obj], list[Obj]]:
    """(scored, ignored objects, DontCare regions) for one class in one frame."""
    scored, ignored, dontcare = [], [], []
    for o in objs:
        if o.cls == "DontCare":
            dontcare.append(o)
        elif o.cls == cls:
            too_small = o.box[3] - o.box[1] < MIN_HEIGHT
            if o.truncation > MAX_TRUNCATION or o.occlusion > MAX_OCCLUSION or too_small:
                ignored.append(o)
            else:
                scored.append(o)
        elif o.cls == NEIGHBOUR.get(cls):
            ignored.append(o)
    return scored, ignored, dontcare


def evaluate(gt: dict[int, list[Obj]], hyps: dict[int, list[Obj]], frames, cls: str) -> dict:
    """CLEAR MOT and ID metrics for one class over the given frames."""
    import motmetrics as mm

    acc = mm.MOTAccumulator(auto_id=False)
    dropped = 0
    for fr in frames:
        scored, ignored, dontcare = split_gt(gt.get(fr, []), cls)
        hs = [h for h in hyps.get(fr, []) if h.cls == cls]
        keep = []
        for h in hs:
            if any(iou(h.box, g.box) >= IOU_MIN for g in scored):
                keep.append(h)
            elif any(iou(h.box, g.box) >= IOU_MIN for g in ignored) or any(covered(h.box, d.box) >= 0.5 for d in dontcare):
                dropped += 1
            else:
                keep.append(h)
        dist = np.full((len(scored), len(keep)), np.nan)
        for i, g in enumerate(scored):
            for j, h in enumerate(keep):
                v = iou(g.box, h.box)
                if v >= IOU_MIN:
                    dist[i, j] = 1.0 - v
        acc.update([g.track_id for g in scored], [h.track_id for h in keep], dist, frameid=fr)
    mh = mm.metrics.create()
    names = ["num_frames", "num_objects", "num_unique_objects", "num_predictions", "num_matches", "num_false_positives",
             "num_misses", "num_switches", "num_fragmentations", "mota", "motp", "idf1", "idp", "idr",
             "mostly_tracked", "partially_tracked", "mostly_lost"]
    s = mh.compute(acc, metrics=names, name=cls)
    out = {k: (float(s[k].iloc[0]) if "mot" in k or k.startswith("id") else int(s[k].iloc[0])) for k in names}
    out["motp_iou"] = 1.0 - out.pop("motp") if out["num_matches"] else None
    out["hyps_dropped_on_ignored"] = dropped
    return out


# --- Python reference tracker ---------------------------------------------------------------

def read_log_detections(path: Path, fps: float) -> dict[int, list[tuple[str, float, tuple]]]:
    """Per-frame detections (source pixels) from a winnow_edge --log JSONL file."""
    out: dict[int, list] = {}
    for line in Path(path).read_text().splitlines():
        r = json.loads(line)
        if r.get("type") != "det":
            continue
        fr = round(r["t"] * fps)
        out[fr] = [(WINNOW_TO_KITTI.get(b[0], b[0]), b[1], tuple(b[2:6])) for b in r["boxes"]]
    return out


def run_reference(dets: dict[int, list], frames, cls: str, **params) -> dict[int, list[Obj]]:
    """The reference tracker on one class's detections, frame by frame (it is class-agnostic)."""
    from winnow_eval.sort_ref import SortReference

    tracker = SortReference(**params)
    out: dict[int, list[Obj]] = {}
    for fr in frames:
        for tid, b in tracker.update([box for c, _, box in dets.get(fr, []) if c == cls]):
            out.setdefault(fr, []).append(Obj(fr, tid, cls, tuple(float(v) for v in b)))
    return out


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--labels", type=Path, required=True, help="KITTI tracking label file (one sequence)")
    ap.add_argument("--tracks", type=Path, required=True, help="winnow_edge --tracks-out CSV")
    ap.add_argument("--log", type=Path, help="winnow_edge --log JSONL, to run the reference tracker on the same detections")
    ap.add_argument("--fps", type=float, default=10.0)
    ap.add_argument("--frames", type=int, required=True, help="number of frames in the sequence")
    ap.add_argument("--out", type=Path, required=True)
    a = ap.parse_args(argv)
    gt = read_kitti_labels(a.labels)
    frames = range(a.frames)
    result = {"labels": a.labels.name, "frames": a.frames, "winnow": {}, "sort_reference": {}}
    ours = read_tracks_csv(a.tracks)
    for cls in ("Car", "Pedestrian"):
        result["winnow"][cls] = evaluate(gt, ours, frames, cls)
    if a.log:
        dets = read_log_detections(a.log, a.fps)
        for cls in ("Car", "Pedestrian"):
            ref = run_reference(dets, frames, cls, max_age=1, min_hits=3, iou_min=0.3)
            result["sort_reference"][cls] = evaluate(gt, ref, frames, cls)
    a.out.write_text(json.dumps(result, indent=2) + "\n")
    print(json.dumps(result, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
