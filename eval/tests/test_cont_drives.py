"""Synthetic continuous drives (SPEC section 11) on hand-made clips."""

import pytest

from winnow_eval.baselines import frame_diff
from winnow_eval.cont_drives import build_drives, compose, drive_id, offsets
from winnow_eval.events import Event
from winnow_eval.scoring import Video, score_selection, total
from winnow_eval.winnow import RiskTrace, select


def clips(n_neg=10, n_pos=5, neg_len=720, pos_len=40):
    seg = {f"n{i:02d}": neg_len for i in range(n_neg)} | {f"p{i:02d}": pos_len for i in range(n_pos)}
    return seg, [f"p{i:02d}" for i in range(n_pos)], [f"n{i:02d}" for i in range(n_neg)]


def test_positives_per_drive_follow_the_negative_hours():
    seg, pos, neg = clips()  # 10 x 720 s = 2 h of negatives
    d = build_drives(seg, pos, neg, 1)
    assert d.negative_hours == pytest.approx(2.0)
    assert d.positives_per_drive == 2
    assert len(d.drives) == 2 and len(d.left_out) == 1
    d4 = build_drives(seg, pos, neg, 4)
    assert d4.positives_per_drive == 8 and d4.drives == () and len(d4.left_out) == 5
    # At least one positive per drive, however short the negatives.
    assert build_drives({**seg, **{c: 1 for c in neg}}, pos, neg, 1).positives_per_drive == 1


def test_every_drive_holds_all_negatives_and_its_own_positives():
    seg, pos, neg = clips(n_pos=7)
    d = build_drives(seg, pos, neg, 1)
    used = []
    for drive in d.drives:
        assert sorted(c for c in drive if c.startswith("n")) == neg
        mine = [c for c in drive if c.startswith("p")]
        assert len(mine) == d.positives_per_drive
        used += mine
    assert len(used) == len(set(used))
    assert sorted(used + list(d.left_out)) == pos


def test_construction_is_fixed_by_the_seed_and_input_order_does_not_matter():
    seg, pos, neg = clips(n_pos=9)
    a = build_drives(seg, pos, neg, 1)
    b = build_drives(seg, list(reversed(pos)), list(reversed(neg)), 1)
    assert a == b
    assert build_drives(seg, pos, neg, 1, seed=15) != a
    # Each drive orders the negatives with its own generator.
    assert len({tuple(c for c in drive if c.startswith("n")) for drive in a.drives}) == len(a.drives)


def test_refuses_overlapping_or_empty_sets():
    seg, pos, neg = clips()
    with pytest.raises(ValueError):
        build_drives(seg, pos, neg + [pos[0]], 1)
    with pytest.raises(ValueError):
        build_drives(seg, [], neg, 1)


def small_world():
    videos = {
        "a": Video("nexar", "a", (10, 20, 30)),
        "b": Video("nexar", "b", (1, 2)),
        "c": Video("nexar", "c", (5, 5, 5, 5)),
    }
    features = {"a": ([0.5, 1.0, 1.5], [1.0, 9.0, 1.0]), "b": ([0.5, 1.0], [0.0, 0.0]),
                "c": ([0.5, 1.0, 1.5, 2.0], [0.0, 0.0, 0.0, 0.0])}
    events = {"a": [Event("nexar", "a", "x", 1.2, 1.8)]}
    traces = {"a": RiskTrace((0.0, 1.0, 2.0), (0.0, 0.9, 0.0)), "b": RiskTrace((0.0, 1.0), (0.0, 0.0)),
              "c": RiskTrace((0.0, 2.0), (0.0, 0.0))}
    return videos, features, events, traces


def test_compose_moves_segments_events_and_signals_by_the_clip_offset():
    from winnow_eval.cont_drives import Drives
    videos, features, events, traces = small_world()
    drives = Drives(1, 1, 0.0, (("b", "a", "c"),), ())
    assert offsets(drives.drives[0], videos) == [0, 2, 5]
    dv, df, de, dt = compose("nexar-cont1", drives, videos, features, events, traces)
    did = drive_id("nexar-cont1", 0)
    assert dv[did].segment_bytes == (1, 2, 10, 20, 30, 5, 5, 5, 5)
    assert de[did] == [Event("nexar-cont1", did, "x", 3.2, 3.8)]
    assert df[did] == ([0.5, 1.0, 2.5, 3.0, 3.5, 5.5, 6.0, 6.5, 7.0], [0.0, 0.0, 1.0, 9.0, 1.0, 0.0, 0.0, 0.0, 0.0])
    assert dt[did].times == (0.0, 1.0, 2.0, 3.0, 4.0, 5.0, 7.0)
    assert dt[did].risk == (0.0, 0.0, 0.0, 0.9, 0.0, 0.0, 0.0)


def test_a_trigger_clip_reaches_into_the_neighbouring_clips():
    # The trigger in clip a (drive time 3.0) makes the clip [t - 15, t + 5] = segments 0-7 of the
    # drive: all of b, a and three of c's four segments. The event is captured either way.
    from winnow_eval.cont_drives import Drives
    videos, features, events, traces = small_world()
    drives = Drives(1, 1, 0.0, (("b", "a", "c"),), ())
    dv, df, de, dt = compose("nexar-cont1", drives, videos, features, events, traces)
    per_clip = total(score_selection(videos, events, frame_diff(videos, features, 5.0)).values())
    on_drive = total(score_selection(dv, de, frame_diff(dv, df, 5.0)).values())
    assert per_clip.captured == on_drive.captured == 1
    assert on_drive.bytes_selected == sum(dv["nexar-cont1-000"].segment_bytes[:8]) == 78
    assert per_clip.bytes_selected == 60  # alone, the clip is all of a
    w = total(score_selection(dv, de, select(dv, dt, 0.5, "rising")).values())
    assert w.captured == 1 and w.false_alarm_clips == 0
