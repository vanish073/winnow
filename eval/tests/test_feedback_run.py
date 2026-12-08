from winnow_eval.feedback_run import covered, overlaps


def test_covered_needs_the_union_to_span_the_whole_window():
    assert covered((5, 8), [(0, 10)])
    assert covered((5, 8), [(6, 9), (0, 6)])   # two clips meeting
    assert not covered((5, 8), [(0, 6), (6.5, 9)])  # a gap
    assert not covered((5, 8), [(5.5, 9)])     # starts late
    assert not covered((5, 8), [])


def test_overlaps_is_strict_at_the_edges():
    assert overlaps((0, 5), [(4, 6)])
    assert not overlaps((0, 5), [(5, 6)])
