"""Winnow as a curve method: risk traces -> triggers -> clips."""

import json

import pytest

from winnow_eval.scoring import Video
from winnow_eval.winnow import RiskTrace, parse_risk_lines, select, threshold_grid


def line(log, times, risk, events=()):
    return json.dumps({"log": log, "frames": len(times), "times": times, "risk": risk, "events": list(events)})


def test_parse_uses_the_log_stem_as_video_id_and_checks_lengths():
    traces = parse_risk_lines([line("/x/00004.jsonl", [0.0, 0.2], [0.0, 0.5], [{"event": "cut_in"}]), ""])
    assert traces["00004"].risk == (0.0, 0.5)
    assert traces["00004"].events[0]["event"] == "cut_in"
    with pytest.raises(ValueError):
        parse_risk_lines([json.dumps({"log": "a.jsonl", "frames": 3, "times": [0.0], "risk": [0.0], "events": []})])
    with pytest.raises(ValueError):
        parse_risk_lines([line("a.jsonl", [0.0], [0.0]), line("b/a.jsonl", [0.0], [0.0])])


def test_select_triggers_when_risk_exceeds_the_threshold_and_uses_the_common_clip():
    videos = {"v": Video("t", "v", tuple([10] * 60))}
    times = [k * 0.2 for k in range(300)]
    risk = [0.0] * 300
    for k in range(150, 160):  # t = 30.0 .. 31.8
        risk[k] = 0.6
    traces = {"v": RiskTrace(tuple(times), tuple(risk))}
    assert select(videos, traces, 0.6) == {"v": set()}             # strictly above
    assert select(videos, traces, 0.5) == {"v": set(range(15, 35))}  # [30 - 15, 30 + 5)
    # A long active event re-triggers every 5 s, extending the clip.
    long = [0.0] * 300
    for k in range(150, 200):  # t = 30.0 .. 39.8
        long[k] = 0.6
    assert select(videos, {"v": RiskTrace(tuple(times), tuple(long))}, 0.5) == {"v": set(range(15, 40))}


def test_rising_policy_triggers_once_per_crossing():
    videos = {"v": Video("t", "v", tuple([10] * 60))}
    times = [k * 0.2 for k in range(300)]
    risk = [0.0] * 300
    for k in list(range(150, 200)) + list(range(260, 265)):  # 30.0-39.8 s, then 52.0-52.8 s
        risk[k] = 0.6
    tr = {"v": RiskTrace(tuple(times), tuple(risk))}
    assert select(videos, tr, 0.5, "rising") == {"v": set(range(15, 35)) | set(range(37, 57))}
    assert select(videos, tr, 0.5, "retrigger")["v"] == set(range(15, 57))  # triggers at 30, 35, 52
    with pytest.raises(ValueError):
        select(videos, tr, 0.5, "sometimes")


def test_select_refuses_videos_without_a_trace():
    with pytest.raises(ValueError):
        select({"v": Video("t", "v", (1, 2))}, {}, 0.1)


def test_threshold_grid_starts_at_zero_and_stays_below_the_maximum():
    traces = {"a": RiskTrace((0, 1, 2, 3), (0.0, 0.2, 0.4, 0.9)), "b": RiskTrace((0,), (0.0,))}
    grid = threshold_grid(traces)
    assert grid[0] == 0.0
    assert all(g < 0.9 for g in grid)
    assert 0.2 in grid and 0.4 in grid
    assert threshold_grid({"a": RiskTrace((0,), (0.0,))}) == [0.0]
