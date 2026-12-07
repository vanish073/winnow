"""Cut short segments of IDD Multimodal drives into reference-encoded videos (blur spot checks).

    python -m winnow_eval.idd_segments --zip /mnt/d/winnow-data/idd/idd_mm_primary.zip --drive d0 \
        --starts 0 1500 3000 --frames 300 --out-dir /mnt/d/winnow-data/idd/segments

IDD Multimodal Primary stores each drive as left-camera JPEG frames with a timestamp per frame
(<drive>/train.csv etc.). A segment is `--frames` consecutive frames from each start index, at the
drive's median frame rate, encoded by eval/reencode.sh (the reference encoding). Output:
<out-dir>/<drive>_<start>.mp4. IDD frames must never be committed or published (IDD licence).
"""

import argparse
import csv
import io
import statistics
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

EVAL_DIR = Path(__file__).resolve().parents[1]
ROOT = "idd_multimodal/primary"


def seconds(ts: str) -> float:
    h, m, s, us = ts.split("-")
    return int(h) * 3600 + int(m) * 60 + int(s) + int(us) / 1e6


def drive_fps(z: zipfile.ZipFile, drive: str) -> float:
    rows = []
    for part in ("train", "val", "test"):
        rows += list(csv.DictReader(io.TextIOWrapper(z.open(f"{ROOT}/{drive}/{part}.csv"), encoding="utf-8")))
    t = sorted((int(r["image_idx"]), seconds(r["timestamp"])) for r in rows)
    gaps = [b[1] - a[1] for a, b in zip(t, t[1:]) if b[0] == a[0] + 1]
    return 1.0 / statistics.median(gaps)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--zip", required=True, type=Path)
    ap.add_argument("--drive", required=True)
    ap.add_argument("--starts", required=True, type=int, nargs="+")
    ap.add_argument("--frames", type=int, default=300)
    ap.add_argument("--out-dir", required=True, type=Path)
    args = ap.parse_args(argv)

    args.out_dir.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(args.zip) as z:
        fps = round(drive_fps(z, args.drive), 3)
        for start in args.starts:
            out = args.out_dir / f"{args.drive}_{start}.mp4"
            with tempfile.TemporaryDirectory() as tmp:
                for k in range(args.frames):
                    name = f"{ROOT}/{args.drive}/leftCamImgs/{start + k:07d}.jpg"
                    (Path(tmp) / f"{k:07d}.jpg").write_bytes(z.read(name))
                mjpeg = Path(tmp) / "frames.mkv"
                subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-y", "-framerate", str(fps), "-i",
                                str(Path(tmp) / "%07d.jpg"), "-c", "copy", str(mjpeg)], check=True)
                subprocess.run(["bash", str(EVAL_DIR / "reencode.sh"), str(mjpeg), str(out)], check=True)
            print(f"{out} ({args.frames} frames at {fps} fps)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
