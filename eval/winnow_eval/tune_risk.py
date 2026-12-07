"""Choose the risk-rule settings on the tune split only (SPEC section 8).

    python -m winnow_eval.tune_risk --dataset nexar --meta /mnt/d/winnow-data/nexar/meta \
        --derived /mnt/d/winnow-data/derived/nexar --logs /mnt/d/winnow-data/derived/nexar-edge \
        --edge ../edge/build-dev/winnow_edge -j 6

For every setting in the round's grid (GRID_R1, GRID_R2), re-runs the tracker and the rules on the saved replay logs
(`winnow_edge risk`), sweeps Winnow's score threshold and scores the curve exactly as run_curve does.

**Objective (fixed before the search): AUC@10% on the tune split** (SPEC section 9), the area under
the recall-vs-bytes envelope up to 10% of the bytes. Ties go to the setting listed first in the grid's order.
The grid's factors include the two the brief asks to measure: TTC from the Kalman filter vs from raw
box differences, and Stage 0 on vs off.

Writes results/<dataset>-tune-risk-grid-r<round>.json: every setting with its summary, and the best one.
"""

import argparse
import itertools
import json
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from winnow_eval.curves import Point, auc_at, recall_at_budget
from winnow_eval.run_curve import load
from winnow_eval.scoring import score_selection, total
from winnow_eval.spec import AUC_MAX_BYTES_FRACTION, BUDGETS, SPEC_VERSION
from winnow_eval.winnow import run_risk, select, threshold_grid

EVAL_DIR = Path(__file__).resolve().parents[1]

# Each factor: name -> list of (label, winnow_edge options). Every combination is one setting.
# "stage0" (--stage0 or not) and "trigger" (the Winnow trigger policy, winnow.select) are not edge options.
# Round 1: the first grid.
GRID_R1 = {
    "stage0": [("on", None), ("off", None)],                 # handled by --stage0, not an option
    "ttc": [("kalman", ["--risk-smooth-ttc", "1"]), ("raw", ["--risk-smooth-ttc", "0"])],
    "ttc_safe": [(str(v), ["--risk-ttc-safe", str(v)]) for v in (3, 4, 6)],
    "ttc_critical": [(str(v), ["--risk-ttc-critical", str(v)]) for v in (0.5, 1.5)],
    "ttc_min_height": [(str(v), ["--risk-ttc-min-height", str(v)]) for v in (0.04, 0.08)],
    "corridor": [(str(v), ["--risk-bottom-half-width", str(v)]) for v in (0.30, 0.45)],
    "enter_frames": [(str(v), ["--risk-enter-frames", str(v)]) for v in (1, 2)],
    "rules": [("all", []), ("closing_only", ["--risk-only", "closing_fast"])],
}

# Round 2, declared after reading round 1 on tune (results/NOTES.md): round 1's clear winners are fixed
# (Stage 0 off, Kalman TTC, ttc_critical 0.5, min height 0.08, 2 enter frames); the new factors
# address what its diagnosis showed (weak separation of event clips, long clips from re-triggering):
# a narrower corridor, closing danger scaled by proximity, and a rising-edge trigger policy.
FIXED_R2 = ["--risk-smooth-ttc", "1", "--risk-ttc-critical", "0.5", "--risk-ttc-min-height", "0.08",
            "--risk-enter-frames", "2"]
GRID_R2 = {
    "stage0": [("off", None)],
    "ttc_safe": [(str(v), ["--risk-ttc-safe", str(v)]) for v in (3, 4, 6)],
    "corridor": [(str(v), ["--risk-bottom-half-width", str(v)]) for v in (0.20, 0.30)],
    "closing_full_height": [(str(v), ["--risk-closing-full-height", str(v)]) for v in (0, 0.3, 0.6)],
    "rules": [("all", []), ("closing_only", ["--risk-only", "closing_fast"])],
    "trigger": [("retrigger", None), ("rising", None)],
}
ROUNDS = {1: (GRID_R1, []), 2: (GRID_R2, FIXED_R2)}


def settings(grid, fixed=()):
    names = list(grid)
    for combo in itertools.product(*(grid[n] for n in names)):
        labels = {n: c[0] for n, c in zip(names, combo)}
        labels.setdefault("trigger", "retrigger")
        opts = list(fixed) + [o for _, c in zip(names, combo) for o in (c[1] or [])]
        yield labels, opts


def summarize(videos, events, traces, thresholds=None, policy="retrigger"):
    thresholds = threshold_grid(traces) if thresholds is None else thresholds
    pts = []
    for th in thresholds:
        t = total(score_selection(videos, events, select(videos, traces, th, policy)).values())
        pts.append(Point(th, t.bytes_fraction, t.recall))
    summary = {f"recall@{b:g}": recall_at_budget(pts, b) for b in BUDGETS}
    summary[f"auc@{AUC_MAX_BYTES_FRACTION:g}"] = auc_at(pts)
    summary["max_bytes_fraction"] = max(p.bytes_fraction for p in pts)
    summary["max_recall"] = max(p.recall for p in pts)
    return summary, pts


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dataset", required=True)
    ap.add_argument("--meta", required=True, type=Path)
    ap.add_argument("--derived", required=True, type=Path)
    ap.add_argument("--logs", required=True, type=Path, help="directory of replay logs from run_edge")
    ap.add_argument("--edge", required=True, type=Path)
    ap.add_argument("-j", "--jobs", type=int, default=4)
    ap.add_argument("--round", type=int, default=2, choices=sorted(ROUNDS))
    args = ap.parse_args(argv)

    videos, _, events, n_split = load(args.dataset, "tune", args.meta, args.derived, partial=False)
    logs = [args.logs / f"{v}.jsonl" for v in sorted(videos)]
    missing = [p for p in logs if not p.exists()]
    if missing:
        raise SystemExit(f"{len(missing)} replay logs missing (e.g. {missing[:3]})")
    manifest = json.loads((args.logs / "manifest.json").read_text())
    if manifest["split"] != "tune":
        raise SystemExit("these logs are not from the tune split")
    key = f"auc@{AUC_MAX_BYTES_FRACTION:g}"

    grid = list(settings(*ROUNDS[args.round]))
    print(f"{len(grid)} settings on {len(videos)} tune videos", flush=True)
    with tempfile.TemporaryDirectory() as tmp:
        def one(i):
            labels, opts = grid[i]
            traces = run_risk(args.edge, logs, Path(tmp) / f"r{i}.jsonl", opts, stage0=labels["stage0"] == "on")
            summary, _ = summarize(videos, events, traces, policy=labels["trigger"])
            (Path(tmp) / f"r{i}.jsonl").unlink()
            return {"labels": labels, "options": opts, "summary": summary}

        rows = []
        with ThreadPoolExecutor(args.jobs) as pool:
            for k, row in enumerate(pool.map(one, range(len(grid))), 1):
                rows.append(row)
                if k % 20 == 0 or k == len(grid):
                    best = max(rows, key=lambda r: r["summary"][key])
                    print(f"{k}/{len(grid)} best so far {best['summary'][key]:.4f} {best['labels']}", flush=True)

    best_i = max(range(len(rows)), key=lambda i: (rows[i]["summary"][key], -i))
    commit = subprocess.run(["git", "rev-parse", "--short", "HEAD"], capture_output=True, text=True,
                            cwd=EVAL_DIR).stdout.strip() or "unknown"
    out = EVAL_DIR / "results" / f"{args.dataset}-tune-risk-grid-r{args.round}.json"
    out.write_text(json.dumps({
        "meta": {"dataset": args.dataset, "split": "tune", "spec_version": SPEC_VERSION, "commit": commit,
                 "videos": len(videos), "videos_in_split": n_split, "objective": key, "round": args.round,
                 "replay": manifest},
        "best": rows[best_i],
        "rows": rows,
    }, indent=1) + "\n")
    print(json.dumps(rows[best_i], indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
