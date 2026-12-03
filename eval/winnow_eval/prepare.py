"""Turn source videos into what the scorer needs (SPEC sections 1, 4, 5).

For each video: reference re-encode -> bytes per 1 s segment -> frame-differencing signal.
Output: one JSON per video in the derived directory. Re-running skips finished videos.

    python -m winnow_eval.prepare --dataset nexar --videos LIST.txt --ref-dir DIR --out-dir DIR
"""

import argparse
import json
import math
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ProcessPoolExecutor, as_completed
from fractions import Fraction
from pathlib import Path

import numpy as np

from winnow_eval.spec import SEGMENT_SECONDS, SPEC_VERSION

REENCODE = Path(__file__).resolve().parents[1] / "reencode.sh"

# Frame differencing features (SPEC section 5).
FD_FPS = 2
FD_W, FD_H = 160, 90


def reencode(src: Path, dst: Path) -> None:
    tmp = dst.with_suffix(".tmp.mp4")
    subprocess.run(["bash", str(REENCODE), str(src), str(tmp)], check=True)
    tmp.rename(dst)


def segment_bytes(ref: Path) -> tuple[list[int], float, str]:
    """Bytes of each GOP, checking GOP k starts within the first frame of second k."""
    probe = subprocess.run(
        ["ffprobe", "-v", "error", "-select_streams", "v:0",
         "-show_entries", "stream=avg_frame_rate", "-show_entries", "packet=pts_time,size,flags",
         "-of", "json", str(ref)],
        check=True, capture_output=True, text=True,
    )
    info = json.loads(probe.stdout)
    fps = Fraction(info["streams"][0]["avg_frame_rate"])
    frame = 1 / float(fps)
    packets = sorted(info["packets"], key=lambda p: float(p["pts_time"]))
    if not packets or "K" not in packets[0]["flags"]:
        raise ValueError(f"{ref}: does not start with a keyframe")

    gops: list[int] = []
    for p in packets:
        t = float(p["pts_time"])
        if "K" in p["flags"]:
            k = len(gops)
            if not (k * SEGMENT_SECONDS - 1e-6 <= t < k * SEGMENT_SECONDS + frame + 1e-6):
                raise ValueError(f"{ref}: keyframe {k} at {t:.4f}s, expected at second {k}")
            gops.append(0)
        gops[-1] += int(p["size"])
    last_start = float(packets[-1]["pts_time"])
    duration = last_start + frame
    # One segment per whole second in which a frame starts (a last frame may overhang the boundary).
    if len(gops) != math.floor(last_start / SEGMENT_SECONDS + 1e-6) + 1:
        raise ValueError(f"{ref}: {len(gops)} GOPs, last frame starts at {last_start:.3f}s")
    return gops, duration, str(fps)


def frame_diff_signal(ref: Path) -> tuple[list[float], list[float]]:
    """Mean absolute difference of consecutive 2 fps grayscale 160x90 frames.

    The value at time t compares the frame at t with the one 1/FD_FPS s earlier.
    """
    raw = subprocess.run(
        ["ffmpeg", "-nostdin", "-v", "error", "-i", str(ref),
         "-vf", f"fps={FD_FPS},scale={FD_W}:{FD_H},format=gray", "-f", "rawvideo", "-"],
        check=True, capture_output=True,
    ).stdout
    frames = np.frombuffer(raw, dtype=np.uint8)
    if frames.size % (FD_W * FD_H):
        raise ValueError(f"{ref}: partial frame in frame-diff output")
    frames = frames.reshape(-1, FD_H, FD_W).astype(np.int16)
    mad = np.abs(np.diff(frames, axis=0)).mean(axis=(1, 2))
    times = [(i + 1) / FD_FPS for i in range(len(mad))]
    return times, [round(float(x), 4) for x in mad]


def prepare_one(dataset: str, src: Path, ref_dir: Path, out_dir: Path) -> str:
    vid = src.stem
    out = out_dir / f"{vid}.json"
    if out.exists():
        return f"skip {vid}"
    ref = ref_dir / f"{vid}.mp4"
    with tempfile.TemporaryDirectory(prefix="winnow-prep-") as tmpdir:
        # Encode and analyse on the local disk; only the finished file crosses to ref_dir.
        # (ref_dir is typically a Windows drive under WSL, where many small reads are slow.)
        work = ref if ref.exists() else Path(tmpdir) / f"{vid}.mp4"
        if not ref.exists():
            reencode(src, work)
        gops, duration, fps = segment_bytes(work)
        times, mad = frame_diff_signal(work)
        if work != ref:
            partial = ref.with_suffix(".tmp.mp4")
            shutil.copyfile(work, partial)
            partial.rename(ref)
    record = {
        "spec_version": SPEC_VERSION,
        "dataset": dataset,
        "video_id": vid,
        "duration": round(duration, 4),
        "fps": fps,
        "segment_bytes": gops,
        "frame_diff": {"fps": FD_FPS, "times": times, "mad": mad},
    }
    tmp = out.with_suffix(".tmp")
    tmp.write_text(json.dumps(record), encoding="utf-8")
    tmp.rename(out)
    return f"done {vid}"


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--dataset", required=True)
    ap.add_argument("--videos", required=True, type=Path, help="text file: one source video path per line")
    ap.add_argument("--ref-dir", required=True, type=Path)
    ap.add_argument("--out-dir", required=True, type=Path)
    ap.add_argument("--workers", type=int, default=2)
    args = ap.parse_args(argv)

    args.ref_dir.mkdir(parents=True, exist_ok=True)
    args.out_dir.mkdir(parents=True, exist_ok=True)
    sources = [Path(line) for line in args.videos.read_text().split() if line]
    failed = 0
    with ProcessPoolExecutor(max_workers=args.workers) as pool:
        futures = {pool.submit(prepare_one, args.dataset, s, args.ref_dir, args.out_dir): s for s in sources}
        for i, fut in enumerate(as_completed(futures), 1):
            try:
                msg = fut.result()
            except Exception as exc:  # report and continue; the summary fails the run
                failed += 1
                msg = f"FAILED {futures[fut].name}: {exc}"
            print(f"[{i}/{len(sources)}] {msg}", flush=True)
    print(f"finished: {len(sources) - failed} ok, {failed} failed", flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
