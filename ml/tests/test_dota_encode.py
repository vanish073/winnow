"""DoTA frames -> reference MP4 (eval/SPEC.md section 12), on hand-made frames."""

import json
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "kaggle" / "jobs"))
import dota_encode as de  # noqa: E402

needs_ffmpeg = pytest.mark.skipif(shutil.which("ffmpeg") is None, reason="needs ffmpeg")


def touch_frames(d: Path, nums, width=6):
    d.mkdir(parents=True, exist_ok=True)
    for n in nums:
        (d / f"{n:0{width}d}.jpg").write_bytes(b"")


def test_clip_dirs_handles_both_layouts_and_refuses_duplicates(tmp_path):
    touch_frames(tmp_path / "frames" / "a_000001" / "images", range(3))
    touch_frames(tmp_path / "other" / "b_000002", range(2))
    assert {k: v.relative_to(tmp_path).as_posix() for k, v in de.clip_dirs(tmp_path).items()} == {
        "a_000001": "frames/a_000001/images", "b_000002": "other/b_000002"}
    touch_frames(tmp_path / "dup" / "a_000001", range(2))
    with pytest.raises(ValueError, match="two frame folders"):
        de.clip_dirs(tmp_path)


def test_frame_pattern_refuses_gaps_and_mixed_widths(tmp_path):
    touch_frames(tmp_path / "ok", range(5, 9))
    assert de.frame_pattern(tmp_path / "ok") == (str(tmp_path / "ok" / "%06d.jpg"), 5, 4)
    touch_frames(tmp_path / "gap", [0, 1, 3])
    with pytest.raises(ValueError, match="gaps"):
        de.frame_pattern(tmp_path / "gap")
    touch_frames(tmp_path / "mixed", [0], width=6)
    touch_frames(tmp_path / "mixed", [1], width=5)
    with pytest.raises(ValueError, match="widths"):
        de.frame_pattern(tmp_path / "mixed")


@needs_ffmpeg
def test_encode_clip_gives_10fps_one_second_gops(tmp_path):
    frames = tmp_path / "c_000010" / "images"
    frames.mkdir(parents=True)
    # 25 frames = 2.5 s at 10 fps: keyframes at 0, 1 and 2 s.
    subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-f", "lavfi", "-i", "testsrc=size=320x180:rate=10",
                    "-frames:v", "25", "-start_number", "0", str(frames / "%06d.jpg")], check=True)
    (tmp_path / "out").mkdir()
    rec = de.encode_clip("c_000010", frames, tmp_path / "out", tmp_path)
    assert rec["frames"] == 25 and rec["bytes"] > 0 and len(rec["sha256"]) == 64
    probe = json.loads(subprocess.run(
        ["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=avg_frame_rate,nb_frames",
         "-show_entries", "packet=pts_time,flags", "-of", "json", str(tmp_path / "out" / "c_000010.mp4")],
        check=True, capture_output=True, text=True).stdout)
    assert probe["streams"][0]["avg_frame_rate"] == "10/1"
    keys = [round(float(p["pts_time"]), 3) for p in probe["packets"] if "K" in p["flags"]]
    assert keys == [0.0, 1.0, 2.0]
    assert len(probe["packets"]) == 25
    assert not (tmp_path / "c_000010.mkv").exists()
