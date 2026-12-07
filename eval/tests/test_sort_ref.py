"""The Python reference tracker (SORT from the paper) and the ground-truth ("oracle") log writer."""

import json
from pathlib import Path

import numpy as np
import pytest

pytest.importorskip("scipy")
from winnow_eval.oracle import write_oracle_log  # noqa: E402
from winnow_eval.sort_ref import SortReference, box_to_z, iou_matrix, x_to_box  # noqa: E402


def test_box_state_round_trip():
    b = np.array([10.0, 20.0, 70.0, 50.0])
    z = box_to_z(b)
    assert z.tolist() == [40.0, 35.0, 1800.0, 2.0]
    assert np.allclose(x_to_box(np.r_[z, 0, 0, 0]), b)


def test_iou_matrix_by_hand():
    a = np.array([[0, 0, 10, 10]], float)
    b = np.array([[5, 0, 15, 10], [20, 20, 30, 30]], float)
    # Overlap 5x10 = 50, union 100 + 100 - 50 = 150.
    assert np.allclose(iou_matrix(a, b), [[50 / 150, 0.0]])


def test_one_moving_object_keeps_one_id():
    ref = SortReference()
    ids = set()
    for k in range(20):
        for tid, box in ref.update([(100 + 5 * k, 100, 160 + 5 * k, 150)]):
            ids.add(tid)
    assert ids == {1}
    # The filter has learned the velocity: a prediction lands near the next box.
    assert ref.tracks[0].x[4] == pytest.approx(5.0, abs=0.5)


def test_min_hits_after_the_first_frames():
    ref = SortReference(min_hits=3)
    for _ in range(5):  # get past the first min_hits frames, when everything is reported
        ref.update([])
    box = (100, 100, 160, 150)
    assert ref.update([box]) == []
    assert ref.update([box]) == []
    assert [t for t, _ in ref.update([box])] == [1]


def test_track_dies_after_max_age_misses():
    ref = SortReference(max_age=1, min_hits=1)
    box = (100, 100, 160, 150)
    ref.update([box])
    ref.update([])
    ref.update([])  # second miss: deleted
    assert [t for t, _ in ref.update([box])] == [2]


def test_oracle_log_has_ground_truth_boxes(tmp_path: Path):
    lab = tmp_path / "0000.txt"
    lab.write_text("0 0 Car 0 1 -1.5 100.0 120.0 200.0 180.0 1.5 1.6 3.9 1 2 30 -1.5\n"
                   "0 1 Van 0 0 -1.5 300 120 380 180 1.5 1.6 3.9 1 2 30 -1.5\n"
                   "1 2 Pedestrian 0 0 0 50 60 70 120 1 1 1 1 1 1 0\n")
    out = tmp_path / "o.jsonl"
    assert write_oracle_log(lab, out, 1242, 375, 10.0, 3) == 2
    lines = [json.loads(x) for x in out.read_text().splitlines()]
    assert lines[0]["type"] == "video" and lines[0]["width"] == 1242
    assert lines[1]["boxes"] == [["car", 0.9, 100.0, 120.0, 200.0, 180.0]]
    assert lines[2]["t"] == pytest.approx(0.1) and lines[2]["boxes"][0][0] == "pedestrian"
    assert lines[3]["boxes"] == []
