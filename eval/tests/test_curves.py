

def test_false_alarms_per_vehicle_day_and_recall_within_a_limit():
    from winnow_eval.curves import fa_per_vehicle_day, recall_at_fa
    assert fa_per_vehicle_day(3, 16 * 3600) == 1.5  # 3 in two vehicle-days
    pts = [(0.5, 0.1), (2.0, 0.3), (4.0, 0.2), (9.0, 0.6)]
    assert [recall_at_fa(pts, x) for x in (1, 3, 5)] == [0.1, 0.3, 0.3]
    assert recall_at_fa([(2.0, 0.4)], 1) == 0.0
