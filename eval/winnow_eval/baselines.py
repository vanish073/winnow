"""Baseline methods (SPEC section 5)."""

import random
from collections.abc import Mapping, Sequence

from winnow_eval.scoring import Video, segments_for_triggers
from winnow_eval.spec import MIN_TRIGGER_GAP_SECONDS, POST_ROLL_SECONDS, PRE_ROLL_SECONDS

CLIP_SEGMENTS = int(PRE_ROLL_SECONDS + POST_ROLL_SECONDS)


def upload_all(videos: Mapping[str, Video]) -> dict[str, set[int]]:
    return {vid: set(range(v.n_segments)) for vid, v in videos.items()}


def random_windows(videos: Mapping[str, Video], budget_fraction: float, seed: int) -> dict[str, set[int]]:
    """Random segment-aligned 20 s windows, no repeats, until the next would exceed the budget."""
    total_bytes = sum(sum(v.segment_bytes) for v in videos.values())
    budget = budget_fraction * total_bytes
    candidates = []
    for vid in sorted(videos):
        n = videos[vid].n_segments
        for start in range(max(1, n - CLIP_SEGMENTS + 1)):
            candidates.append((vid, start))
    random.Random(seed).shuffle(candidates)

    selection: dict[str, set[int]] = {}
    spent = 0
    for vid, start in candidates:
        v = videos[vid]
        chosen = selection.setdefault(vid, set())
        new = [k for k in range(start, min(v.n_segments, start + CLIP_SEGMENTS)) if k not in chosen]
        cost = sum(v.segment_bytes[k] for k in new)
        if spent + cost > budget:
            break
        chosen.update(new)
        spent += cost
    return selection


def threshold_triggers(times: Sequence[float], values: Sequence[float], threshold: float) -> list[float]:
    """Trigger where value > threshold, at least MIN_TRIGGER_GAP seconds apart (first one wins)."""
    triggers: list[float] = []
    for t, x in zip(times, values, strict=True):
        if x > threshold and (not triggers or t - triggers[-1] >= MIN_TRIGGER_GAP_SECONDS):
            triggers.append(t)
    return triggers


def frame_diff(
    videos: Mapping[str, Video],
    features: Mapping[str, tuple[Sequence[float], Sequence[float]]],
    threshold: float,
) -> dict[str, set[int]]:
    """features[vid] = (times, mean absolute differences) from `winnow_eval.features`."""
    out = {}
    for vid, v in videos.items():
        times, mad = features[vid]
        out[vid] = segments_for_triggers(threshold_triggers(times, mad, threshold), v.n_segments)
    return out
