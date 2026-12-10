"""Synthetic continuous drives from Nexar clips (eval/SPEC.md section 11).

A drive is a list of clip ids. Its segments are the clips' segments end to end, and each clip's
events, frame-differencing signal and Winnow risk trace move by the clip's offset in segments, so
the scorer and every method treat a drive as one source video.
"""

import random
from collections.abc import Mapping, Sequence
from dataclasses import dataclass

from winnow_eval.events import Event
from winnow_eval.scoring import Video
from winnow_eval.spec import CONT_SEED, SEGMENT_SECONDS
from winnow_eval.winnow import RiskTrace


@dataclass(frozen=True)
class Drives:
    rate_per_hour: float
    positives_per_drive: int
    negative_hours: float
    drives: tuple[tuple[str, ...], ...]
    left_out: tuple[str, ...]


def build_drives(n_segments: Mapping[str, int], positives: Sequence[str], negatives: Sequence[str],
                 rate_per_hour: float, seed: int = CONT_SEED) -> Drives:
    """SPEC 11 construction. n_segments: segment count of every clip."""
    neg = sorted(negatives)
    pos = sorted(positives)
    if set(neg) & set(pos):
        raise ValueError("a clip is both positive and negative")
    if not neg or not pos:
        raise ValueError("need negative and positive clips")
    hours = sum(n_segments[c] for c in neg) * SEGMENT_SECONDS / 3600
    m = max(1, round(rate_per_hour * hours))
    shuffled = list(pos)
    random.Random(seed).shuffle(shuffled)
    n_drives = len(shuffled) // m
    groups = [shuffled[i * m:(i + 1) * m] for i in range(n_drives)]
    left_out = tuple(shuffled[n_drives * m:])
    drives = []
    for k, group in enumerate(groups):
        rng = random.Random(seed * 1000 + k)
        order = list(neg)
        rng.shuffle(order)
        for p in group:
            order.insert(rng.randint(0, len(order)), p)
        drives.append(tuple(order))
    return Drives(rate_per_hour, m, hours, tuple(drives), left_out)


def drive_id(dataset: str, k: int) -> str:
    return f"{dataset}-{k:03d}"


def offsets(clips: Sequence[str], videos: Mapping[str, Video]) -> list[int]:
    out, o = [], 0
    for c in clips:
        out.append(o)
        o += videos[c].n_segments
    return out


def compose(dataset: str, drives: Drives, videos: Mapping[str, Video],
            features: Mapping[str, tuple[Sequence[float], Sequence[float]]],
            events: Mapping[str, list[Event]], traces: Mapping[str, RiskTrace] | None = None):
    """(videos, features, events, traces) for the drives, keyed by drive id; traces None if not given."""
    d_videos, d_features, d_events, d_traces = {}, {}, {}, ({} if traces is not None else None)
    for k, clips in enumerate(drives.drives):
        did = drive_id(dataset, k)
        offs = offsets(clips, videos)
        seg: list[int] = []
        ft: list[float] = []
        fv: list[float] = []
        evs: list[Event] = []
        tt: list[float] = []
        tr: list[float] = []
        for c, o in zip(clips, offs, strict=True):
            seg.extend(videos[c].segment_bytes)
            times, mad = features[c]
            ft.extend(t + o for t in times)
            fv.extend(mad)
            for e in events.get(c, []):
                evs.append(Event(dataset, did, e.type, e.t_start + o, e.t_end + o, e.certainty))
            if traces is not None:
                t = traces[c]
                tt.extend(x + o for x in t.times)
                tr.extend(t.risk)
        d_videos[did] = Video(dataset, did, tuple(seg))
        d_features[did] = (ft, fv)
        if evs:
            d_events[did] = evs
        if traces is not None:
            d_traces[did] = RiskTrace(tuple(tt), tuple(tr))  # per-event details are not scored
    return d_videos, d_features, d_events, d_traces
