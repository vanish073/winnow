"""Python reference tracker: SORT as described in Bewley et al., "Simple Online and Realtime
Tracking", ICIP 2016 (arXiv:1602.00763). Written from the paper for this project, with NumPy and
SciPy; it is the independent baseline the C++ tracker (edge/src/tracker.cpp) is compared with.

Per the paper: state [u, v, s, r, u', v', s'] (box centre, area, aspect ratio, and velocities of the
first three), a constant-velocity Kalman filter with frame steps, IoU association solved with the
Hungarian algorithm (scipy.optimize.linear_sum_assignment) and rejected below iou_min, a new track
for every unmatched detection, deletion after max_age frames without a match, and output only for
tracks matched in this frame that have min_hits consecutive matches (or during the first min_hits
frames of the sequence). Class-agnostic: run it once per class.
"""

from __future__ import annotations

import numpy as np
from scipy.optimize import linear_sum_assignment

# Transition (constant velocity, one frame per step) and measurement matrices.
_F = np.eye(7)
_F[0, 4] = _F[1, 5] = _F[2, 6] = 1.0
_H = np.eye(4, 7)
# Noise: measurement noise larger on area and aspect ratio than on position; process noise small,
# smallest on the area rate; initial velocities very uncertain.
_R = np.diag([1.0, 1.0, 10.0, 10.0])
_Q = np.diag([1.0, 1.0, 1.0, 1e-2, 1e-2, 1e-2, 1e-4])
_P0 = np.diag([10.0, 10.0, 10.0, 10.0, 1e4, 1e4, 1e4])


def box_to_z(b) -> np.ndarray:
    w, h = b[2] - b[0], b[3] - b[1]
    return np.array([b[0] + w / 2, b[1] + h / 2, w * h, w / h])


def x_to_box(x) -> np.ndarray:
    s, r = max(x[2], 0.0), x[3]
    w = np.sqrt(s * r) if r > 0 else 0.0
    h = s / w if w > 0 else 0.0
    return np.array([x[0] - w / 2, x[1] - h / 2, x[0] + w / 2, x[1] + h / 2])


def iou_matrix(a: np.ndarray, b: np.ndarray) -> np.ndarray:
    """IoU of every box in a (n x 4) with every box in b (m x 4)."""
    ix = np.clip(np.minimum(a[:, None, 2], b[None, :, 2]) - np.maximum(a[:, None, 0], b[None, :, 0]), 0, None)
    iy = np.clip(np.minimum(a[:, None, 3], b[None, :, 3]) - np.maximum(a[:, None, 1], b[None, :, 1]), 0, None)
    inter = ix * iy
    area_a = (a[:, 2] - a[:, 0]) * (a[:, 3] - a[:, 1])
    area_b = (b[:, 2] - b[:, 0]) * (b[:, 3] - b[:, 1])
    union = area_a[:, None] + area_b[None, :] - inter
    return np.where(union > 0, inter / np.where(union > 0, union, 1), 0.0)


class _Track:
    def __init__(self, box, tid: int):
        self.x = np.r_[box_to_z(box), 0.0, 0.0, 0.0]
        self.P = _P0.copy()
        self.id = tid
        self.since_update = 0
        self.streak = 0

    def predict(self) -> np.ndarray:
        if self.x[2] + self.x[6] <= 0:  # area would go negative: stop shrinking
            self.x[6] = 0.0
        self.x = _F @ self.x
        self.P = _F @ self.P @ _F.T + _Q
        if self.since_update > 0:
            self.streak = 0
        self.since_update += 1
        return x_to_box(self.x)

    def update(self, box) -> None:
        y = box_to_z(box) - _H @ self.x
        S = _H @ self.P @ _H.T + _R
        K = self.P @ _H.T @ np.linalg.inv(S)
        self.x = self.x + K @ y
        self.P = (np.eye(7) - K @ _H) @ self.P
        self.since_update = 0
        self.streak += 1


class SortReference:
    def __init__(self, max_age: int = 1, min_hits: int = 3, iou_min: float = 0.3):
        self.max_age, self.min_hits, self.iou_min = max_age, min_hits, iou_min
        self.tracks: list[_Track] = []
        self.frame = 0
        self.next_id = 1

    def update(self, dets) -> list[tuple[int, np.ndarray]]:
        """dets: list of (x0, y0, x1, y1) for one frame. Returns [(track id, box)] to report."""
        self.frame += 1
        dets = np.asarray(dets, dtype=float).reshape(-1, 4)
        preds = [t.predict() for t in self.tracks]
        keep = [i for i, p in enumerate(preds) if np.all(np.isfinite(p))]
        self.tracks = [self.tracks[i] for i in keep]
        preds = np.array([preds[i] for i in keep]).reshape(-1, 4)

        matched_dets: set[int] = set()
        if len(dets) and len(preds):
            iou = iou_matrix(dets, preds)
            rows, cols = linear_sum_assignment(-iou)
            for d, t in zip(rows, cols):
                if iou[d, t] >= self.iou_min:
                    self.tracks[t].update(dets[d])
                    matched_dets.add(int(d))
        for d in range(len(dets)):
            if d not in matched_dets:
                tr = _Track(dets[d], self.next_id)
                tr.streak = 1
                self.next_id += 1
                self.tracks.append(tr)

        out = []
        for t in self.tracks:
            if t.since_update == 0 and (t.streak >= self.min_hits or self.frame <= self.min_hits):
                out.append((t.id, x_to_box(t.x)))
        self.tracks = [t for t in self.tracks if t.since_update <= self.max_age]
        return out
