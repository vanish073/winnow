"""Hand-made cases for SPEC sections 3-5 and 9."""

import pytest

from winnow_eval.baselines import random_windows, threshold_triggers, upload_all
from winnow_eval.curves import Point, auc_at, recall_at_budget
from winnow_eval.events import Event
from winnow_eval.scoring import (
    Video,
    clip_for_trigger,
    clips_from_segments,
    score_selection,
    score_video,
    total,
    window_segments,
)


def ev(t0, t1, certainty="sure", vid="v"):
    return Event("test", vid, "near_miss", t0, t1, certainty)


def video(n=40, size=100, vid="v"):
    return Video("test", vid, tuple([size] * n))


# --- SPEC 3: which segments an event needs ---------------------------------

@pytest.mark.parametrize(
    "t0,t1,expected",
    [
        (19.233, 19.8, [19]),          # inside one segment
        (18.633, 19.5, [18, 19]),      # crosses a boundary
        (3.0, 5.0, [3, 4]),            # ends exactly on a boundary: segment 5 not needed
        (3.2, 3.2, [3]),               # instantaneous
        (3.0, 3.0, [3]),               # instantaneous on a boundary
        (38.5, 41.0, [38, 39]),        # clipped to the video
    ],
)
def test_window_segments(t0, t1, expected):
    assert list(window_segments(t0, t1, 40)) == expected


def test_event_outside_video_is_an_error():
    with pytest.raises(ValueError):
        score_video(video(10), [ev(12.0, 13.0)], set())


# --- SPEC 3: capture, lead-up, partial ---------------------------------------

def test_capture_needs_every_window_segment():
    s = score_video(video(), [ev(18.6, 20.5)], {18, 19})
    assert (s.captured, s.partial_captured) == (0, 1)   # 2 of 3 segments: partial only
    s = score_video(video(), [ev(18.6, 20.5)], {18, 19, 20})
    assert s.captured == 1


def test_lead_up_needs_five_seconds_before():
    e = ev(20.0, 21.0)
    assert score_video(video(), [e], {20}).lead_up_captured == 0
    assert score_video(video(), [e], set(range(15, 21))).lead_up_captured == 1
    assert score_video(video(), [e], set(range(16, 21))).lead_up_captured == 0


def test_unsure_events_are_ignored():
    s = score_video(video(), [ev(10, 11, "unsure")], set(range(5, 15)))
    assert (s.events, s.captured, s.unsure_ignored, s.false_alarm_clips) == (0, 0, 1, 0)


# --- SPEC 4: bytes ---------------------------------------------------------------

def test_bytes_count_distinct_segments_once():
    v = Video("test", "v", (10, 20, 30, 40))
    s = score_video(v, [], {1, 2})
    assert (s.bytes_selected, s.bytes_total) == (50, 100)


def test_out_of_range_selection_is_an_error():
    with pytest.raises(ValueError):
        score_video(video(5), [], {5})


# --- SPEC 5: clip shape and merging --------------------------------------------

def test_clip_shape_is_20_segments_snapped_outward():
    assert list(clip_for_trigger(30.0, 60)) == list(range(15, 35))
    assert list(clip_for_trigger(30.4, 60)) == list(range(15, 36))   # outward: 21 segments
    assert list(clip_for_trigger(3.0, 60)) == list(range(0, 8))      # clipped at the start
    assert list(clip_for_trigger(58.0, 60)) == list(range(43, 60))   # clipped at the end


def test_overlapping_clips_merge():
    assert clips_from_segments({1, 2, 3, 7, 8}) == [range(1, 4), range(7, 9)]


def test_false_alarm_is_a_clip_touching_no_event():
    s = score_video(video(), [ev(5, 6)], {4, 5, 20, 21})
    assert (s.clips, s.false_alarm_clips) == (2, 1)


def test_min_gap_between_triggers():
    times = [0, 1, 2, 5, 6, 11]
    assert threshold_triggers(times, [9] * 6, 1.0) == [0, 5, 11]
    assert threshold_triggers(times, [0, 9, 0, 0, 9, 0], 1.0) == [1, 6]


def test_upload_all_captures_everything_at_full_bytes():
    vids = {"a": video(vid="a"), "b": video(vid="b")}
    evs = {"a": [ev(3, 4, vid="a")], "b": [ev(30, 32, vid="b")]}
    t = total(score_selection(vids, evs, upload_all(vids)).values())
    assert (t.recall, t.bytes_fraction) == (1.0, 1.0)


def test_random_windows_never_exceed_budget_and_are_reproducible():
    vids = {f"v{i}": Video("t", f"v{i}", tuple(range(1, 41))) for i in range(30)}
    total_bytes = 30 * sum(range(1, 41))
    for budget in (0.01, 0.05, 0.2):
        sel = random_windows(vids, budget, seed=3)
        spent = sum(sum(vids[v].segment_bytes[k] for k in s) for v, s in sel.items())
        assert spent <= budget * total_bytes
        assert sel == random_windows(vids, budget, seed=3)


# --- SPEC 9: curve summaries ---------------------------------------------------

def test_recall_at_budget_uses_only_real_points():
    pts = [Point(0, 0.01, 0.2), Point(1, 0.04, 0.5), Point(2, 0.06, 0.9)]
    assert recall_at_budget(pts, 0.05) == 0.5      # no interpolation toward 0.9
    assert recall_at_budget(pts, 0.005) == 0.0
    assert recall_at_budget(pts, 0.06) == 0.9


def test_auc_step_envelope():
    # recall 0 until 0.02, then 0.5 until 0.06, then 1.0 to 0.10
    pts = [Point(0, 0.02, 0.5), Point(1, 0.06, 1.0), Point(2, 0.5, 1.0)]
    expected = (0.5 * 0.04 + 1.0 * 0.04) / 0.10
    assert auc_at(pts) == pytest.approx(expected)


def test_auc_ignores_dominated_points():
    pts = [Point(0, 0.02, 0.5), Point(1, 0.05, 0.3)]
    assert auc_at(pts) == pytest.approx(0.5 * 0.08 / 0.10)
