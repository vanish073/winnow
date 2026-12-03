"""prepare: segment sizes line up with seconds, and the frame-diff signal has the right shape."""

import json
import shutil
import subprocess

import pytest

from winnow_eval.prepare import prepare_one

pytestmark = pytest.mark.skipif(shutil.which("ffmpeg") is None, reason="ffmpeg not installed")


def test_prepare_one(tmp_path):
    src = tmp_path / "clip.mp4"
    subprocess.run(
        ["ffmpeg", "-nostdin", "-v", "error", "-y", "-f", "lavfi",
         "-i", "testsrc2=size=320x180:rate=25:duration=6.5", "-c:v", "libx264", "-g", "100", str(src)],
        check=True,
    )
    ref_dir, out_dir = tmp_path / "ref", tmp_path / "out"
    ref_dir.mkdir()
    out_dir.mkdir()
    assert prepare_one("t", src, ref_dir, out_dir) == "done clip"
    rec = json.loads((out_dir / "clip.json").read_text())
    assert len(rec["segment_bytes"]) == 7                    # 6.5 s -> segments 0..6
    assert all(b > 0 for b in rec["segment_bytes"])
    assert rec["segment_bytes"][0] > rec["segment_bytes"][1] * 0.5   # keyframe-led first segment is not tiny
    fd = rec["frame_diff"]
    assert fd["times"][0] == 0.5 and len(fd["times"]) == len(fd["mad"]) == 12
    assert prepare_one("t", src, ref_dir, out_dir) == "skip clip"   # idempotent



@pytest.mark.parametrize("frames,segments", [(1170, 39), (1171, 40)])
def test_segment_count_at_a_second_boundary(tmp_path, frames, segments):
    # 30 fps. 1170 frames: the last starts at 38.967 s, so no frame starts in second 39 -> 39 segments.
    # 1171 frames: the last starts at exactly 39.000 s -> segment 39 exists -> 40 segments.
    src = tmp_path / "edge.mp4"
    subprocess.run(
        ["ffmpeg", "-nostdin", "-v", "error", "-y", "-f", "lavfi",
         "-i", "testsrc2=size=160x90:rate=30", "-frames:v", str(frames), "-c:v", "libx264", str(src)],
        check=True,
    )
    ref_dir, out_dir = tmp_path / "ref", tmp_path / "out"
    ref_dir.mkdir()
    out_dir.mkdir()
    prepare_one("t", src, ref_dir, out_dir)
    rec = json.loads((out_dir / "edge.json").read_text())
    assert len(rec["segment_bytes"]) == segments
