"""Capture, recall, bytes and false alarms (SPEC sections 3, 4, 5, 9).

Everything works on segment indices: segment k covers [k, k+1) seconds of the reference encoding.
"""

import math
from collections.abc import Iterable, Mapping
from dataclasses import dataclass

from winnow_eval.events import Event
from winnow_eval.spec import (
    LEAD_UP_SECONDS,
    PARTIAL_CAPTURE_FRACTION,
    POST_ROLL_SECONDS,
    PRE_ROLL_SECONDS,
)


@dataclass(frozen=True)
class Video:
    dataset: str
    video_id: str
    segment_bytes: tuple[int, ...]

    @property
    def n_segments(self) -> int:
        return len(self.segment_bytes)


def window_segments(t_start: float, t_end: float, n_segments: int) -> range:
    """Segments that must be uploaded for [t_start, t_end] to count as covered (SPEC 3)."""
    first = math.floor(t_start)
    last_exclusive = max(math.ceil(t_end), first + 1)
    return range(max(0, first), min(n_segments, last_exclusive))


def lead_up_segments(t_start: float, n_segments: int) -> range:
    """Segments covering [t_start - LEAD_UP, t_start)."""
    first = math.floor(max(0.0, t_start - LEAD_UP_SECONDS))
    return range(first, min(n_segments, math.floor(t_start)))


def clip_for_trigger(t: float, n_segments: int) -> range:
    """The common clip shape [t - PRE, t + POST], snapped outward to segments (SPEC 5)."""
    first = math.floor(max(0.0, t - PRE_ROLL_SECONDS))
    last_exclusive = math.ceil(min(float(n_segments), t + POST_ROLL_SECONDS))
    last_exclusive = max(last_exclusive, first + 1)
    return range(first, min(n_segments, last_exclusive))


def segments_for_triggers(triggers: Iterable[float], n_segments: int) -> set[int]:
    selected: set[int] = set()
    for t in triggers:
        selected.update(clip_for_trigger(t, n_segments))
    return selected


def clips_from_segments(selected: Iterable[int]) -> list[range]:
    """Merged clips: maximal runs of consecutive selected segments."""
    runs: list[range] = []
    for k in sorted(set(selected)):
        if runs and runs[-1].stop == k:
            runs[-1] = range(runs[-1].start, k + 1)
        else:
            runs.append(range(k, k + 1))
    return runs


@dataclass(frozen=True)
class VideoScore:
    """Per-video counts, kept separate so the bootstrap can resample videos."""

    events: int
    captured: int
    lead_up_captured: int
    partial_captured: int
    unsure_ignored: int
    bytes_selected: int
    bytes_total: int
    clips: int
    false_alarm_clips: int
    seconds: float


def score_video(video: Video, events: list[Event], selected: set[int]) -> VideoScore:
    n = video.n_segments
    bad = [k for k in selected if not 0 <= k < n]
    if bad:
        raise ValueError(f"{video.video_id}: selected segments out of range: {bad[:5]}")
    sure = [e for e in events if e.certainty == "sure"]
    unsure = [e for e in events if e.certainty == "unsure"]

    captured = lead = partial = 0
    for e in events:
        if not window_segments(e.t_start, e.t_end, n):
            raise ValueError(f"{video.video_id}: event [{e.t_start}, {e.t_end}] outside {n} s video")
    for e in sure:
        need = window_segments(e.t_start, e.t_end, n)
        got = sum(1 for k in need if k in selected)
        if len(need) and got == len(need):
            captured += 1
            if all(k in selected for k in lead_up_segments(e.t_start, n)):
                lead += 1
        if len(need) and got / len(need) >= PARTIAL_CAPTURE_FRACTION:
            partial += 1

    sure_segs = {k for e in sure for k in window_segments(e.t_start, e.t_end, n)}
    unsure_segs = {k for e in unsure for k in window_segments(e.t_start, e.t_end, n)}
    clips = clips_from_segments(selected)
    false_alarms = sum(
        1 for c in clips if not any(k in sure_segs or k in unsure_segs for k in c)
    )

    return VideoScore(
        events=len(sure),
        captured=captured,
        lead_up_captured=lead,
        partial_captured=partial,
        unsure_ignored=len(unsure),
        bytes_selected=sum(video.segment_bytes[k] for k in selected),
        bytes_total=sum(video.segment_bytes),
        clips=len(clips),
        false_alarm_clips=false_alarms,
        seconds=float(n),
    )


@dataclass(frozen=True)
class Totals:
    events: int
    captured: int
    lead_up_captured: int
    partial_captured: int
    bytes_selected: int
    bytes_total: int
    clips: int
    false_alarm_clips: int
    seconds: float

    @property
    def recall(self) -> float:
        return self.captured / self.events if self.events else float("nan")

    @property
    def bytes_fraction(self) -> float:
        return self.bytes_selected / self.bytes_total if self.bytes_total else float("nan")


def total(scores: Iterable[VideoScore]) -> Totals:
    s = list(scores)
    return Totals(
        events=sum(v.events for v in s),
        captured=sum(v.captured for v in s),
        lead_up_captured=sum(v.lead_up_captured for v in s),
        partial_captured=sum(v.partial_captured for v in s),
        bytes_selected=sum(v.bytes_selected for v in s),
        bytes_total=sum(v.bytes_total for v in s),
        clips=sum(v.clips for v in s),
        false_alarm_clips=sum(v.false_alarm_clips for v in s),
        seconds=sum(v.seconds for v in s),
    )


def score_selection(
    videos: Mapping[str, Video],
    events_by_video: Mapping[str, list[Event]],
    selection: Mapping[str, set[int]],
) -> dict[str, VideoScore]:
    """Score one operating point. Videos missing from `selection` uploaded nothing."""
    unknown = set(selection) - set(videos)
    if unknown:
        raise ValueError(f"selection has unknown videos: {sorted(unknown)[:5]}")
    return {
        vid: score_video(v, events_by_video.get(vid, []), selection.get(vid, set()))
        for vid, v in videos.items()
    }
