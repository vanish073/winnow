"""Curve summaries and bootstrap intervals (SPEC section 9)."""

import random
from collections.abc import Mapping, Sequence
from dataclasses import dataclass

from winnow_eval.scoring import VideoScore, total
from winnow_eval.spec import AUC_MAX_BYTES_FRACTION, BOOTSTRAP_RESAMPLES


@dataclass(frozen=True)
class Point:
    knob: float
    bytes_fraction: float
    recall: float


def recall_at_budget(points: Sequence[Point], budget: float) -> float:
    """Highest recall among real points with bytes <= budget. No interpolation."""
    eligible = [p.recall for p in points if p.bytes_fraction <= budget + 1e-12]
    return max(eligible, default=0.0)


def auc_at(points: Sequence[Point], max_bytes: float = AUC_MAX_BYTES_FRACTION) -> float:
    """Area under the step-wise upper envelope on [0, max_bytes], divided by max_bytes."""
    steps = sorted((p.bytes_fraction, p.recall) for p in points if p.bytes_fraction <= max_bytes)
    area, best, prev_x = 0.0, 0.0, 0.0
    for x, r in steps:
        area += best * (x - prev_x)
        best, prev_x = max(best, r), x
    area += best * (max_bytes - prev_x)
    return area / max_bytes


def points_from_scores(sweep: Mapping[float, Mapping[str, VideoScore]], ids: Sequence[str]) -> list[Point]:
    pts = []
    for knob, per_video in sweep.items():
        t = total(per_video[v] for v in ids)
        pts.append(Point(knob, t.bytes_fraction, t.recall))
    return pts


@dataclass(frozen=True)
class Interval:
    value: float
    low: float
    high: float


def bootstrap(
    sweep: Mapping[float, Mapping[str, VideoScore]],
    statistic,
    resamples: int = BOOTSTRAP_RESAMPLES,
    seed: int = 0,
) -> Interval:
    """95% percentile interval of `statistic(points)`, resampling videos with replacement."""
    ids = sorted(next(iter(sweep.values())).keys())
    value = statistic(points_from_scores(sweep, ids))
    rng = random.Random(seed)
    stats = sorted(
        statistic(points_from_scores(sweep, [rng.choice(ids) for _ in ids]))
        for _ in range(resamples)
    )
    lo = stats[int(0.025 * (resamples - 1))]
    hi = stats[int(round(0.975 * (resamples - 1)))]
    return Interval(value, lo, hi)


def fa_per_vehicle_day(false_alarm_clips: int, seconds: float) -> float:
    """False alarms per 8 h of footage (SPEC 9; on synthetic drives SPEC 11)."""
    from winnow_eval.spec import VEHICLE_DAY_HOURS
    return false_alarm_clips / (seconds / 3600 / VEHICLE_DAY_HOURS)


def recall_at_fa(points: Sequence[tuple[float, float]], limit: float) -> float:
    """Highest recall among real points (fa per vehicle-day, recall) with fa <= limit."""
    return max((r for fa, r in points if fa <= limit + 1e-12), default=0.0)
