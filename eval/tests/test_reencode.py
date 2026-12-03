"""eval/reencode.sh must produce exactly the reference encoding of SPEC section 1."""

import json
import math
import shutil
import subprocess
from fractions import Fraction
from pathlib import Path

import pytest

SCRIPT = Path(__file__).resolve().parents[1] / "reencode.sh"

pytestmark = pytest.mark.skipif(
    shutil.which("ffmpeg") is None or shutil.which("ffprobe") is None,
    reason="ffmpeg/ffprobe not installed",
)


def _make_source(path: Path, size: str, rate: str, seconds: int) -> None:
    """A deliberately awkward source: B-frames, scene-cut keyframes, long GOP, audio track."""
    subprocess.run(
        [
            "ffmpeg", "-nostdin", "-hide_banner", "-loglevel", "error", "-y",
            "-f", "lavfi", "-i", f"testsrc2=size={size}:rate={rate}:duration={seconds}",
            "-f", "lavfi", "-i", f"sine=frequency=440:duration={seconds}",
            "-c:v", "libx264", "-preset", "ultrafast", "-bf", "3", "-g", "250",
            "-c:a", "aac", "-shortest", str(path),
        ],
        check=True,
    )


def _probe(path: Path) -> dict:
    out = subprocess.run(
        [
            "ffprobe", "-v", "error", "-show_streams", "-show_format",
            "-show_entries", "frame=pts_time,key_frame,pict_type",
            "-of", "json", str(path),
        ],
        check=True, capture_output=True, text=True,
    ).stdout
    return json.loads(out)


def _reencode(src: Path, dst: Path) -> dict:
    subprocess.run(["bash", str(SCRIPT), str(src), str(dst)], check=True)
    return _probe(dst)


def _check_reference(info: dict, max_w: int, max_h: int, max_fps: Fraction) -> None:
    streams = info["streams"]
    assert [s["codec_type"] for s in streams] == ["video"], "audio/other streams must be removed"
    v = streams[0]
    assert v["codec_name"] == "h264"
    assert v["profile"] == "High"
    assert v["pix_fmt"] == "yuv420p"
    assert v["width"] <= max_w and v["height"] <= max_h
    assert v["width"] % 2 == 0 and v["height"] % 2 == 0
    fps = Fraction(v["avg_frame_rate"])
    assert fps <= max_fps

    frames = info["frames"]
    assert all(f["pict_type"] != "B" for f in frames), "no B-frames allowed"

    times = [float(f["pts_time"]) for f in frames]
    key_times = [float(f["pts_time"]) for f in frames if f["key_frame"] == 1]
    duration = times[-1]
    # Expected: the first frame at or after every whole second is a keyframe, and no others.
    expected = []
    for k in range(0, math.floor(duration) + 1):
        first = next((t for t in times if t >= k - 1e-6), None)
        if first is not None and (not expected or first != expected[-1]):
            expected.append(first)
    assert key_times == expected, f"keyframes {key_times} != expected {expected}"

    # VBV guarantee (maxrate 4 Mbps, bufsize 8 Mbit): bits in any span <= 4 Mbps * span + 8 Mbit.
    # Average bitrate alone is the wrong check on short clips; the buffer may be spent up front.
    # Allowance: one frame of duration (the last frame's time isn't in its pts) + 64 KB of container.
    total_bits = int(info["format"]["size"]) * 8
    span = duration + 1 / float(fps)
    bound = 4_000_000 * span + 8_000_000 + 64 * 1024 * 8
    assert total_bits <= bound, f"{total_bits} bits exceeds the VBV bound {bound:.0f}"


def test_ntsc_rate_with_audio_and_bframes(tmp_path):
    src, dst = tmp_path / "src.mp4", tmp_path / "ref.mp4"
    _make_source(src, "640x360", "30000/1001", 5)
    info = _reencode(src, dst)
    _check_reference(info, 1920, 1080, Fraction(30000, 1001))
    assert Fraction(info["streams"][0]["avg_frame_rate"]) == Fraction(30000, 1001)


def test_high_res_high_fps_is_capped(tmp_path):
    src, dst = tmp_path / "src.mp4", tmp_path / "ref.mp4"
    _make_source(src, "2560x1440", "60", 3)
    info = _reencode(src, dst)
    _check_reference(info, 1920, 1080, Fraction(30))
    v = info["streams"][0]
    assert (v["width"], v["height"]) == (1920, 1080)
    assert Fraction(v["avg_frame_rate"]) == 30
