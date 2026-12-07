"""Replay every reference video of a split through winnow_edge and keep one log per video.

    python -m winnow_eval.run_edge --dataset nexar --split tune \
        --ref /mnt/d/winnow-data/nexar/ref --out /mnt/d/winnow-data/derived/nexar-edge \
        --edge edge/build-rel/winnow_edge --model edge/models/winnow_yolo11n_int8.onnx -j 6

Runs `replay --speed 0 --no-stage0`: as fast as possible, so the detector sees every sampled frame
(no drops, results don't depend on machine load), and every GOP decoded. Each GOP line still says
what Stage 0 would have decided, so `winnow_edge risk --stage0` replays exactly the frames a
Stage-0 run would detect (a ctest checks the equivalence). The real-time drop rate is measured
separately (M2 gate: 0.5% at 5 fps on 1 CPU).

Logs are written to a temporary name and renamed when complete, so an interrupted run never leaves a
truncated log behind; re-running skips finished videos. `manifest.json` records the settings, the
binary's version and the model's sha256; a re-run with different settings refuses to mix logs.
"""

import argparse
import hashlib
import json
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

from winnow_eval.splits import read_split_file

EVAL_DIR = Path(__file__).resolve().parents[1]


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def replay_args(edge: Path, model: Path, video: Path, log: Path, detect_fps: float) -> list[str]:
    return [str(edge), "replay", "--video", str(video), "--model", str(model), "--speed", "0", "--no-stage0",
            "--detect-fps", f"{detect_fps:g}", "--threads", "1", "--log", str(log)]


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dataset", required=True)
    ap.add_argument("--split", required=True, choices=["tune", "test"])
    ap.add_argument("--ref", required=True, type=Path, help="directory of reference encodings <id>.mp4")
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("--edge", required=True, type=Path)
    ap.add_argument("--model", required=True, type=Path)
    ap.add_argument("--detect-fps", type=float, default=5.0)
    ap.add_argument("-j", "--jobs", type=int, default=4)
    ap.add_argument("--limit", type=int, default=0, help="only the first N videos (smoke runs)")
    ap.add_argument("--allow-missing", action="store_true",
                    help="run the videos whose reference encoding exists; re-run later for the rest")
    args = ap.parse_args(argv)

    splits = read_split_file(EVAL_DIR / "splits" / f"{args.dataset}.csv")
    ids = sorted(v for v, s in splits.items() if s == args.split)
    if args.limit:
        ids = ids[: args.limit]
    missing = [v for v in ids if not (args.ref / f"{v}.mp4").exists()]
    if missing and not args.allow_missing:
        raise SystemExit(f"{len(missing)} reference videos missing (e.g. {missing[:3]})")
    if missing:
        print(f"{len(missing)} reference videos not ready yet; skipping them this time", flush=True)
        ids = [v for v in ids if v not in set(missing)]

    version = subprocess.run([str(args.edge), "--version"], check=True, capture_output=True, text=True).stdout.strip()
    settings = {"dataset": args.dataset, "split": args.split, "edge_version": version,
                "model_sha256": sha256(args.model), "detect_fps": args.detect_fps,
                "args": replay_args(Path("winnow_edge"), Path("MODEL"), Path("VIDEO"), Path("LOG"), args.detect_fps)[1:]}
    args.out.mkdir(parents=True, exist_ok=True)
    manifest = args.out / "manifest.json"
    if manifest.exists():
        old = json.loads(manifest.read_text())
        # The binary's version is recorded, not compared: rebuilding for the risk rules doesn't change
        # what replay logs (the model, sampling and arguments do).
        if {k: v for k, v in old.items() if k != "edge_version"} != {k: v for k, v in settings.items() if k != "edge_version"}:
            raise SystemExit(f"{manifest} was written with other settings:\n{old}\nnow:\n{settings}")
    else:
        manifest.write_text(json.dumps(settings, indent=1) + "\n")

    todo = [v for v in ids if not (args.out / f"{v}.jsonl").exists()]
    print(f"{len(ids) - len(todo)} done, {len(todo)} to run", flush=True)
    env = {**os.environ, "ORT_DISABLE_TELEMETRY": "1"}

    def one(vid: str) -> str:
        tmp = args.out / f"{vid}.jsonl.tmp"
        r = subprocess.run(replay_args(args.edge, args.model, args.ref / f"{vid}.mp4", tmp, args.detect_fps),
                           capture_output=True, text=True, env=env)
        if r.returncode != 0:
            tmp.unlink(missing_ok=True)
            raise RuntimeError(f"{vid}: exit {r.returncode}: {r.stderr.strip()[-500:]}")
        tmp.rename(args.out / f"{vid}.jsonl")
        return vid

    failed = 0
    with ThreadPoolExecutor(args.jobs) as pool:
        futures = [pool.submit(one, v) for v in todo]
        for i, fut in enumerate(as_completed(futures), 1):
            try:
                fut.result()
            except RuntimeError as e:
                failed += 1
                print(e, file=sys.stderr, flush=True)
            if i % 25 == 0 or i == len(todo):
                print(f"{i}/{len(todo)}", flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
