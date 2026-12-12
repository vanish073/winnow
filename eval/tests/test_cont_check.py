"""Trigger comparison for the SPEC 11 approximation check."""

from winnow_eval.cont_check import compare, to_clip_time


def test_drive_time_maps_to_clip_time():
    starts, clips = [0.0, 40.0, 79.5], ["a", "b", "c"]
    assert to_clip_time(0.0, starts, clips) == ("a", 0.0)
    assert to_clip_time(41.5, starts, clips) == ("b", 1.5)
    assert to_clip_time(79.5, starts, clips) == ("c", 0.0)


def test_matches_need_the_same_clip_and_one_second():
    virtual = [("a", 10.0), ("b", 3.0), ("c", 7.0)]
    real = [("a", 10.8), ("b", 4.5), ("d", 7.0), ("a", 30.0)]
    r = compare(virtual, real)
    assert (r["virtual_matched"], r["virtual_triggers"]) == (1, 3)
    assert (r["real_matched"], r["real_triggers"]) == (1, 4)
    assert compare([], [])["virtual_share"] is None
