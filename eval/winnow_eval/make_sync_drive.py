"""S12 gate: a synthetic drive whose every frame says which frame it is (docs/DASHBOARD.md section 5).

    python -m winnow_eval.make_sync_drive --out /mnt/d/winnow-data/synthetic/sync60s.mp4

60 s at 1280x720, 30 fps. Each frame carries its index as a 16-bit barcode (blocks of 40x40 px, white
for 1, black for 0, most significant bit first) twice: top left and bottom right. A white 120x80 box
moves on a Lissajous path at up to 8 px per frame, so a box drawn one frame late is visibly off.
Frames are rendered losslessly, then encoded with the reference encoding (`eval/reencode.sh`). Writes
`<out>.path.json`: the box of every frame index. Synthetic: no real footage.
"""

import argparse
import json
import math
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

W, H, FPS = 1280, 720, 30
BITS, BLOCK = 16, 40
BOX_W, BOX_H = 120, 80
EVAL_DIR = Path(__file__).resolve().parents[1]


def box_at(i: int) -> tuple[int, int, int, int]:
    """The box (x0, y0, x1, y1) in frame i: centre on a Lissajous path, at most 8 px per frame."""
    t = i / FPS
    cx = 640 + 380 * math.sin(2 * math.pi * t / 12.0)
    cy = 400 + 200 * math.sin(2 * math.pi * t / 10.0 + 0.7)
    x0, y0 = round(cx - BOX_W / 2), round(cy - BOX_H / 2)
    return x0, y0, x0 + BOX_W, y0 + BOX_H


def barcode_origins() -> list[tuple[int, int]]:
    """Top-left corners of the two barcodes."""
    return [(0, 0), (W - BITS * BLOCK, H - BLOCK)]


def read_barcode(gray: np.ndarray, x: int, y: int, block: float = BLOCK) -> int | None:
    """Index from the barcode at (x, y) in a grey image (H x W), sampling each block's middle half.

    None if any block is ambiguous (mean between 64 and 192)."""
    v = 0
    for b in range(BITS):
        x0 = x + b * block
        a = gray[int(y + block / 4):int(y + 3 * block / 4), int(x0 + block / 4):int(x0 + 3 * block / 4)]
        m = float(a.mean())
        if 64 < m < 192:
            return None
        v = (v << 1) | (1 if m >= 192 else 0)
    return v


def render(i: int, bg: np.ndarray) -> np.ndarray:
    f = bg.copy()
    for x, y in barcode_origins():
        for b in range(BITS):
            on = (i >> (BITS - 1 - b)) & 1
            f[y:y + BLOCK, x + b * BLOCK:x + (b + 1) * BLOCK] = 255 if on else 0
    x0, y0, x1, y1 = box_at(i)
    f[y0:y1, x0:x1] = 255
    return f


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("--seconds", type=int, default=60)
    a = ap.parse_args(argv)
    n = a.seconds * FPS
    # A dim diagonal gradient, so the encoder has something to encode besides the marks.
    yy, xx = np.mgrid[0:H, 0:W]
    g = (60 + 50 * (xx / W) + 30 * (yy / H)).astype(np.uint8)
    bg = np.repeat(g[:, :, None], 3, axis=2)
    a.out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        lossless = Path(tmp) / "sync.mkv"
        enc = subprocess.Popen(["ffmpeg", "-loglevel", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24",
                                "-s", f"{W}x{H}", "-r", str(FPS), "-i", "-", "-c:v", "ffv1", str(lossless)],
                               stdin=subprocess.PIPE)
        for i in range(n):
            enc.stdin.write(render(i, bg).tobytes())
        enc.stdin.close()
        if enc.wait() != 0:
            raise SystemExit("ffmpeg (lossless) failed")
        subprocess.run([str(EVAL_DIR / "reencode.sh"), str(lossless), str(a.out)], check=True)
    path = {"synthetic": True, "width": W, "height": H, "fps": FPS, "bits": BITS, "block": BLOCK,
            "barcodes": barcode_origins(), "boxes": [box_at(i) for i in range(n)]}
    a.out.with_suffix(".path.json").write_text(json.dumps(path))
    print(json.dumps({"out": str(a.out), "frames": n}))
    return 0


if __name__ == "__main__":
    sys.exit(main())
