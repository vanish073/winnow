"""How far SPEC 11's virtual drives are from a real continuous replay (docs/EVALUATION.md section 2).

SPEC 11 scores per-clip signals laid end to end. This writes one drive of a `tune` continuous
dataset as a single video, replays it once with the S7 settings, and compares its Winnow triggers
with the virtual drive's, clip by clip in clip time, at three thresholds of the Nexar tune grid.
Reported, not a gate. Tune only.

    python -m winnow_eval.cont_check --result results/nexar-cont4-tune.json --drive 0 \
        --meta /mnt/d/winnow-data/nexar/meta --ref /mnt/d/winnow-data/nexar/ref \
        --derived /mnt/d/winnow-data/derived/nexar --logs /mnt/d/winnow-data/derived/nexar-edge \
        --edge ../edge/build-rel/winnow_edge --model ../edge/models/winnow_yolo11n_int8.onnx \
        --work /mnt/d/winnow-data/cont-check
"""

import argparse
import bisect
import json
import os
import subprocess
import sys
from pathlib import Path

from winnow_eval import make_drive
from winnow_eval.run_edge import replay_args
from winnow_eval.winnow import WINNOW_STAGE0, rising_triggers, run_risk

EVAL_DIR = Path(__file__).resolve().parents[1]
MATCH_SECONDS = 1.0
GRID_QUANTILES = (0.25, 0.50, 0.75)


def to_clip_time(t: float, starts: list[float], clips: list[str]) -> tuple[str, float]:
    i = bisect.bisect_right(starts, t) - 1
    return clips[i], t - starts[i]


def match_share(a: list[tuple[str, float]], b: list[tuple[str, float]]) -> tuple[int, int]:
    """(matched, total): triggers in a with a trigger of b in the same clip within MATCH_SECONDS."""
    by_clip: dict[str, list[float]] = {}
    for c, t in b:
        by_clip.setdefault(c, []).append(t)
    hit = sum(1 for c, t in a if any(abs(t - u) <= MATCH_SECONDS for u in by_clip.get(c, [])))
    return hit, len(a)


def compare(virtual: list[tuple[str, float]], real: list[tuple[str, float]]) -> dict:
    vh, vn = match_share(virtual, real)
    rh, rn = match_share(real, virtual)
    return {"virtual_triggers": vn, "virtual_matched": vh, "real_triggers": rn, "real_matched": rh,
            "virtual_share": vh / vn if vn else None, "real_share": rh / rn if rn else None}


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--result", required=True, type=Path)
    ap.add_argument("--drive", type=int, default=0)
    ap.add_argument("--meta", required=True, type=Path)
    ap.add_argument("--ref", required=True, type=Path)
    ap.add_argument("--derived", required=True, type=Path)
    ap.add_argument("--logs", required=True, type=Path, help="per-clip replay logs of the split (S7)")
    ap.add_argument("--edge", required=True, type=Path)
    ap.add_argument("--model", required=True, type=Path)
    ap.add_argument("--work", required=True, type=Path)
    args = ap.parse_args(argv)

    res = json.loads(args.result.read_text())
    meta = res["meta"]
    if meta["split"] != "tune" or not meta.get("synthetic"):
        raise SystemExit("the check runs on a tune continuous-drive result only")
    clips = meta["drives"]["clips"][args.drive]
    manifest = json.loads((args.logs / "manifest.json").read_text())
    if manifest["split"] != "tune":
        raise SystemExit("per-clip logs must be the tune logs")

    args.work.mkdir(parents=True, exist_ok=True)
    video = args.work / f"drive{args.drive}.mp4"
    if not video.exists():
        listing = args.work / f"drive{args.drive}.clips.txt"
        listing.write_text("".join(f"{c}\n" for c in clips))
        make_drive.main(["--split", "tune", "--clips", str(listing), "--meta", str(args.meta),
                         "--ref", str(args.ref), "--out", str(video)])
    drive = json.loads(video.with_suffix(".json").read_text())
    log = args.work / f"drive{args.drive}.jsonl"
    if not log.exists():
        tmp = log.with_suffix(".tmp.jsonl")
        detect_fps = manifest["detect_fps"]
        subprocess.run(replay_args(args.edge, args.model, video, tmp, detect_fps), check=True,
                       env={**os.environ, "ORT_DISABLE_TELEMETRY": "1"})
        tmp.rename(log)

    real = run_risk(args.edge, [log], args.work / "real-risk.jsonl", stage0=WINNOW_STAGE0)[log.stem]
    included = [c["id"] for c in drive["clips"]]
    real_starts = [c["offset_s"] for c in drive["clips"]]

    per_clip = run_risk(args.edge, [args.logs / f"{c}.jsonl" for c in clips], args.work / "clip-risk.jsonl",
                        stage0=WINNOW_STAGE0)
    v_starts, v_times, v_risk, o = [], [], [], 0
    for c in clips:
        v_starts.append(float(o))
        tr = per_clip[c]
        v_times.extend(t + o for t in tr.times)
        v_risk.extend(tr.risk)
        o += len(json.loads((args.derived / f"{c}.json").read_text())["segment_bytes"])

    knobs = sorted(p["knob"] for p in json.loads((EVAL_DIR / "results" / "nexar-tune.json").read_text())
                   ["results"]["winnow"]["points"])
    rows = []
    for q in GRID_QUANTILES:
        th = knobs[min(len(knobs) - 1, int(q * len(knobs)))]
        v = [to_clip_time(t, v_starts, clips) for t in rising_triggers(v_times, v_risk, th)]
        v = [(c, t) for c, t in v if c in set(included)]
        r = [to_clip_time(t, real_starts, included) for t in rising_triggers(real.times, real.risk, th)]
        rows.append({"grid_quantile": q, "threshold": th, **compare(v, r)})
    out = {"result": str(args.result.name), "drive": args.drive, "clips": len(clips), "clips_in_video": len(included),
           "dropped": drive.get("dropped", []), "video_seconds": drive["duration_s"],
           "match_seconds": MATCH_SECONDS, "rows": rows}
    (EVAL_DIR / "results" / f"{args.result.stem}-approx-check.json").write_text(json.dumps(out, indent=1) + "\n")
    print(json.dumps(out, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
