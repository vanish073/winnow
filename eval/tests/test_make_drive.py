import shutil
from pathlib import Path

import pytest

from winnow_eval.make_drive import cut_clips, join, order_ids, probe

IDS = ["01", "02", "03", "04", "05", "06"]
POS = {"01", "02", "03"}  # like Nexar: every positive id before every negative


def test_mixed_alternates_positives_and_negatives():
    assert order_ids(IDS, POS, "mixed") == ["01", "04", "02", "05", "03", "06"]


def test_any_keeps_id_order_and_kinds_filter():
    assert order_ids(IDS, POS, "any") == IDS
    assert order_ids(IDS, POS, "positive") == ["01", "02", "03"]
    assert order_ids(IDS, POS, "negative") == ["04", "05", "06"]


# --exact (docs/BUGS.md #89): the drive is cut inside its last clip.
TINY = Path(__file__).resolve().parents[2] / "edge" / "tests" / "data" / "tiny.mp4"


def test_cut_clips_shortens_the_last_clip_and_drops_an_event_the_cut_removes():
    clips = [{"id": "a", "offset_s": 0.0, "duration_s": 40.0, "event": {"t_start": 19.0, "t_end": 19.2}},
             {"id": "b", "offset_s": 40.0, "duration_s": 40.0, "event": {"t_start": 70.0, "t_end": 70.2}},
             {"id": "c", "offset_s": 80.0, "duration_s": 40.0}]
    cut = cut_clips(clips, 60.0)
    assert [c["id"] for c in cut] == ["a", "b"]
    assert cut[0] == clips[0]
    assert cut[1] == {"id": "b", "offset_s": 40.0, "duration_s": 20.0}
    assert "event" in clips[1]  # the input is not changed
    # A cut after the event ends keeps it.
    assert cut_clips(clips, 75.0)[1]["event"] == {"t_start": 70.0, "t_end": 70.2}
    # A cut on a clip boundary keeps whole clips only.
    assert [c["id"] for c in cut_clips(clips, 80.0)] == ["a", "b"]


@pytest.mark.skipif(shutil.which("ffmpeg") is None or not TINY.exists(), reason="needs ffmpeg and the test video")
def test_join_cuts_the_drive_to_the_given_length(tmp_path):
    whole = tmp_path / "whole.mp4"
    join([TINY, TINY], whole)
    full = probe(whole)["duration"]
    cut = tmp_path / "cut.mp4"
    join([TINY, TINY], cut, end_s=full - 1.0)
    got = probe(cut)["duration"]
    assert full > 2.0
    assert abs(got - (full - 1.0)) <= 0.1, (full, got)
