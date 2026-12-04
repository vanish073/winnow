"""Tracker evaluation: hand-computed MOTA / IDF1 cases and the KITTI ignore rules."""

from pathlib import Path

import pytest

pytest.importorskip("motmetrics")
from winnow_eval.mot import Obj, evaluate, read_kitti_labels, read_tracks_csv  # noqa: E402


def car(fr, tid, x, y=100, w=60, h=50, cls="Car", trunc=0, occ=0):
    return Obj(fr, tid, cls, (x, y, x + w, y + h), trunc, occ)


def frames_of(objs):
    out = {}
    for o in objs:
        out.setdefault(o.frame, []).append(o)
    return out


def test_perfect_tracking():
    gt = frames_of([car(f, 7, 10 * f) for f in range(4)])
    hyp = frames_of([car(f, 1, 10 * f) for f in range(4)])
    r = evaluate(gt, hyp, range(4), "Car")
    assert r["mota"] == 1.0 and r["idf1"] == 1.0 and r["num_switches"] == 0
    assert r["motp_iou"] == pytest.approx(1.0)


def test_one_id_switch_by_hand():
    # One object over 4 frames, tracked as id 1 then id 2.
    # MOTA = 1 - (FN 0 + FP 0 + IDSW 1) / 4 = 0.75.
    # IDF1: best one-to-one mapping covers 2 frames: IDTP 2, IDFP 2, IDFN 2 -> 2*2 / (2*2 + 2 + 2) = 0.5.
    gt = frames_of([car(f, 7, 10 * f) for f in range(4)])
    hyp = frames_of([car(f, 1 if f < 2 else 2, 10 * f) for f in range(4)])
    r = evaluate(gt, hyp, range(4), "Car")
    assert r["num_switches"] == 1
    assert r["mota"] == pytest.approx(0.75)
    assert r["idf1"] == pytest.approx(0.5)


def test_misses_and_false_positives_by_hand():
    # 3 frames, one object; frame 1 missed; frame 2 has an extra hypothesis far away.
    # MOTA = 1 - (1 FN + 1 FP + 0) / 3 = 1/3.
    gt = frames_of([car(f, 7, 100) for f in range(3)])
    hyp = frames_of([car(0, 1, 100), car(2, 1, 100), car(2, 2, 500)])
    r = evaluate(gt, hyp, range(3), "Car")
    assert (r["num_misses"], r["num_false_positives"]) == (1, 1)
    assert r["mota"] == pytest.approx(1 / 3)


def test_ignored_ground_truth_is_neither_missed_nor_a_false_positive():
    gt = frames_of([
        car(0, 1, 100, cls="Van"),            # neighbouring class
        car(0, 2, 300, trunc=1),              # truncated
        car(0, 3, 500, h=20),                 # shorter than 25 px
        Obj(0, -1, "DontCare", (700, 50, 900, 250)),
    ])
    hyp = frames_of([car(0, 1, 100), car(0, 2, 300), car(0, 3, 500, h=20), car(0, 4, 760, y=100)])
    r = evaluate(gt, hyp, range(1), "Car")
    assert r["num_objects"] == 0
    assert r["num_false_positives"] == 0
    assert r["hyps_dropped_on_ignored"] == 4


def test_hypothesis_on_a_scored_object_is_kept_even_near_dontcare():
    gt = frames_of([car(0, 1, 100), Obj(0, -1, "DontCare", (90, 90, 170, 160))])
    hyp = frames_of([car(0, 9, 102)])
    r = evaluate(gt, hyp, range(1), "Car")
    assert r["num_matches"] == 1 and r["hyps_dropped_on_ignored"] == 0


def test_readers(tmp_path: Path):
    lab = tmp_path / "0000.txt"
    lab.write_text("0 0 Car 0 1 -1.5 100.0 120.0 200.0 180.0 1.5 1.6 3.9 1 2 30 -1.5\n"
                   "0 -1 DontCare -1 -1 -10 300 100 400 160 -1 -1 -1 -1000 -1000 -1000 -10\n")
    g = read_kitti_labels(lab)
    assert g[0][0] == Obj(0, 0, "Car", (100.0, 120.0, 200.0, 180.0), 0, 1)
    assert g[0][1].cls == "DontCare" and g[0][1].track_id == -1
    tr = tmp_path / "t.csv"
    tr.write_text("frame,t,id,class,score,x0,y0,x1,y1\n3,0.300,5,car,0.9,1,2,3,4\n3,0.300,6,truck,0.8,5,6,7,8\n")
    h = read_tracks_csv(tr)
    assert [o.cls for o in h[3]] == ["Car", "truck"]
