from pathlib import Path

import pytest

from winnow_eval.demo_run import check_drive_split, held_clip_id, placed, shifted, stream_key
from winnow_eval.splits import read_split_file

EVAL_DIR = Path(__file__).resolve().parents[1]
KEY = ("30/1", "1/15360", (1280, 720), "h264")


def fake_probe(path: Path) -> dict:
    other = path.stem == "b"
    return {"fps": "30/1", "time_base": "1/15360", "size": (1920, 1080) if other else (1280, 720), "codec": "h264"}


def test_the_held_clip_is_the_first_tune_clip_outside_the_drive_with_its_format(tmp_path):
    for v in ("a", "b", "c", "d", "t"):
        (tmp_path / f"{v}.mp4").write_bytes(b"")
    split_of = {"a": "tune", "b": "tune", "c": "tune", "d": "tune", "t": "test"}
    # a is in the drive, b has another format, so c; test clips are never chosen.
    assert held_clip_id(split_of, {"a"}, tmp_path, KEY, fake_probe) == "c"
    assert held_clip_id({"t": "test", "d": "tune"}, set(), tmp_path, KEY, fake_probe) == "d"
    with pytest.raises(SystemExit):
        held_clip_id({"t": "test"}, set(), tmp_path, KEY, fake_probe)


def test_a_drive_with_any_clip_outside_tune_is_refused():
    split_of = read_split_file(EVAL_DIR / "splits" / "nexar.csv")
    tune = sorted(v for v, s in split_of.items() if s == "tune")[:3]
    test = sorted(v for v, s in split_of.items() if s == "test")[:1]
    check_drive_split({"split": "tune", "clips": [{"id": v} for v in tune]}, split_of)
    with pytest.raises(SystemExit):
        check_drive_split({"split": "tune", "clips": [{"id": v} for v in tune + test]}, split_of)
    with pytest.raises(SystemExit):
        check_drive_split({"split": "test", "clips": [{"id": v} for v in tune]}, split_of)
    # The split file has no "train" split at all (docs/BUGS.md #73).
    assert set(split_of.values()) == {"tune", "test"}


def test_times_shift_in_their_own_offset():
    assert shifted("2026-11-20T08:15:00+05:30", 540.4) == "2026-11-20T08:24:00+05:30"
    assert shifted("2026-11-20T23:59:30+05:30", 60) == "2026-11-21T00:00:30+05:30"


def test_stream_key_ignores_duration():
    assert stream_key({"fps": "30/1", "time_base": "1/15360", "size": [1280, 720], "codec": "h264", "duration": 4}) == KEY


def test_counts_positions_in_the_exported_index_shape():
    # The shape winnowctl export-snapshot writes (docs/BUGS.md #75).
    index = {"rows": [
        {"lat": 12.9, "illustrative": True, "tod": "morning"},
        {"lat": None, "illustrative": False, "tod": "morning"},
        {"lat": 13.0, "illustrative": False, "tod": None},
    ]}
    assert placed(index) == {"placed": 2, "placed_illustrative": 1, "tod": {"morning": 2, None: 1}}
