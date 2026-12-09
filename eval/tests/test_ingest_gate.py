from winnow_eval.ingest_gate import clip_row_from_meta, event_rows_from_meta, track_rows_from_meta

META = {"v": 1, "vehicle": "car-1", "drive": "d", "clip": {"start": 3, "end": 8, "triggers": [6], "value": 0.25,
                                                         "button": True},
        "events": [{"type": "closing_fast", "track": 4, "class": "car", "start": 5, "end": 6, "peak_t": 5.5, "peak": 0.25}],
        "tracks": [{"track": 9, "class": "bus", "first": 3, "last": 7, "frames": 5, "max_risk": 0},
                   {"track": 4, "class": "car", "first": 4, "last": 6, "frames": 3, "max_risk": 0.25}]}


def test_meta_maps_to_the_rows_winnowctl_prints():
    assert clip_row_from_meta("ab", 10, META) == {
        "id": "ab", "vehicle": "car-1", "drive": "d", "object_key": "clips/ab.mp4", "bytes": 10, "media_start": 3,
        "media_end": 8, "triggers": [6], "value": 0.25, "button": True, "config_version": None}
    assert event_rows_from_meta("ab", META) == [{"clip_id": "ab", "idx": 0, "type": "closing_fast", "track": 4,
                                                  "class": "car", "t_start": 5, "t_end": 6, "peak_t": 5.5, "peak": 0.25}]
    # Tracks come back in track order, as `winnowctl rows` sorts them.
    assert [r["track"] for r in track_rows_from_meta("ab", META)] == [4, 9]
    assert track_rows_from_meta("ab", META)[1]["first_t"] == 3
