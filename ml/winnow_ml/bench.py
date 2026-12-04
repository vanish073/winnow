"""Latency of an ONNX detector under ONNX Runtime on CPU (model forward only: letterbox and NMS excluded).

    python -m winnow_ml.bench --model m.onnx --threads 1 --frames 200 --images frames/

Run inside `docker run --cpus=N` to measure a CPU-limited edge box. Threads should equal N.
"""

import argparse
import json
import platform
import statistics
import sys
import time
from pathlib import Path

import numpy as np
import onnxruntime as ort
from PIL import Image

from winnow_ml.quantize import letterbox


def bench(model: Path, threads: int, frames: int, images: list[Path], warmup: int = 20, spin: bool = True) -> dict:
    so = ort.SessionOptions()
    so.intra_op_num_threads = threads
    so.inter_op_num_threads = 1
    so.graph_optimization_level = ort.GraphOptimizationLevel.ORT_ENABLE_ALL
    # Spinning worker threads burn a container's CPU quota while idle and get it throttled.
    so.add_session_config_entry("session.intra_op.allow_spinning", "1" if spin else "0")
    sess = ort.InferenceSession(str(model), so, providers=["CPUExecutionProvider"])
    inp = sess.get_inputs()[0]
    size = inp.shape[-1]
    if not images:
        raise ValueError("no input images")
    batch = []
    for p in images[:32]:
        with Image.open(p) as im:
            batch.append(letterbox(im, size)[None])
    for i in range(warmup):
        sess.run(None, {inp.name: batch[i % len(batch)]})
    times = []
    for i in range(frames):
        x = batch[i % len(batch)]
        t0 = time.perf_counter()
        sess.run(None, {inp.name: x})
        times.append((time.perf_counter() - t0) * 1000)
    times.sort()
    q = lambda f: times[min(len(times) - 1, int(f * len(times)))]
    return {"model": model.name, "threads": threads, "spin": spin, "frames": frames, "imgsz": size,
            "ms_p50": round(statistics.median(times), 2), "ms_p90": round(q(0.9), 2), "ms_p99": round(q(0.99), 2),
            "fps_p50": round(1000 / statistics.median(times), 1),
            "onnxruntime": ort.__version__, "cpu": platform.processor() or platform.machine()}


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--model", type=Path, required=True, action="append")
    ap.add_argument("--threads", type=int, required=True)
    ap.add_argument("--frames", type=int, default=200)
    ap.add_argument("--images", type=Path, required=True)
    ap.add_argument("--no-spin", action="store_true", help="disable ORT thread spin-waiting")
    a = ap.parse_args(argv)
    imgs = sorted(p for p in a.images.iterdir() if p.suffix.lower() in (".jpg", ".png"))
    for m in a.model:
        print(json.dumps(bench(m, a.threads, a.frames, imgs, spin=not a.no_spin)), flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
