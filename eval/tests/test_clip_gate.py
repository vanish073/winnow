from winnow_eval.clip_gate import event_coverage, first_field, lead_up_problems


def clip(i, start, end, triggers, continues=None, missing=0.0):
    return {"id": i, "start": start, "end": end, "triggers": triggers, "continues": continues,
            "missing_lead_up_s": missing}


def test_full_lead_up_passes():
    assert lead_up_problems([clip(0, 100.0, 121.0, [115.5])], 15) == {0: []}


def test_short_lead_up_fails_unless_at_drive_start():
    p = lead_up_problems([clip(0, 100.0, 121.0, [110.0]), clip(1, 0.0, 12.0, [7.0])], 15)
    assert len(p[0]) == 1 and "lead-up 10.000 s" in p[0][0]
    assert p[1] == []


def test_a_continuing_clip_must_start_where_the_previous_ended():
    ok = lead_up_problems([clip(0, 100.0, 121.0, [115.0]), clip(1, 121.0, 130.0, [125.0], continues=0)], 15)
    assert ok == {0: [], 1: []}
    gap = lead_up_problems([clip(0, 100.0, 121.0, [115.0]), clip(1, 122.0, 130.0, [125.0], continues=0)], 15)
    assert "starts +1.000 s from its end" in gap[1][0]


def test_lead_up_lost_to_the_ring_fails():
    p = lead_up_problems([clip(0, 100.0, 121.0, [115.0], missing=2.0)], 15)
    assert "lost 2.000 s" in p[0][0]


def test_event_coverage_follows_continuing_clips_back():
    clips = [clip(0, 100.0, 121.0, [115.0]), clip(1, 121.0, 140.0, [125.0], continues=0)]
    cov = event_coverage([{"t_start": 126.0, "t_end": 127.0}, {"t_start": 300.0, "t_end": 301.0}],
                         [115.0, 125.0], clips, 15, 5)
    assert cov[0]["trigger"] == 115.0 and cov[0]["clip"] == 1 and cov[0]["video_before_onset_s"] == 26.0
    assert cov[1]["trigger"] is None and "clip" not in cov[1]


def test_first_field_ignores_side_data_fields():
    assert first_field("1,\n") == "1"
    assert first_field("1\n") == "1"
    assert first_field("0,I,\n") == "0"
    assert first_field("") == ""
