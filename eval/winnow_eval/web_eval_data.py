"""Copy the headline evaluation results into the dashboard's eval page (docs/SEARCH.md section 4).

Reads eval/results/<dataset>-<split>.json and writes web/public/eval-data/<dataset>-<split>.json with
the fields the page draws: the run's identity (dataset, split, spec, commit, date, sizes), for the
synthetic drives (SPEC 11) how they were built, and each method's points (with false alarms per
vehicle-day where scored) and summary. Numbers only; no video, frames, labels or clip lists.

    uv run python -m winnow_eval.web_eval_data [--results eval/results] [--out web/public/eval-data]
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path

RUNS = tuple(f"{d}-{s}" for d in ("nexar", "nexar-cont1", "nexar-cont4") for s in ("test", "tune"))
META = ("dataset", "split", "spec_version", "commit", "date", "videos", "events", "partial", "synthetic")
# How the synthetic drives were built (SPEC 11); not the drives' clip lists.
DRIVES = ("rate_per_hour", "positives_per_drive", "count", "drive_hours_total", "achieved_events_per_hour",
          "positives_left_out")
POINT = ("bytes_fraction", "recall", "recall_low", "recall_high", "fa_per_vehicle_day")


def convert(src: dict) -> dict:
    meta = {k: src["meta"][k] for k in META if k in src["meta"]}
    if "drives" in src["meta"]:
        meta["drives"] = {k: src["meta"]["drives"][k] for k in DRIVES}
    methods = {}
    for name, m in src["results"].items():
        pts = [{k: p[k] for k in POINT if k in p} for p in m["points"]]
        pts.sort(key=lambda p: p["bytes_fraction"])
        out = {"points": pts, "summary": m["summary"]}
        # Bootstrap intervals over videos at the headline budgets, and random's seed count.
        for k in ("summary_ci", "seeds"):
            if k in m:
                out[k] = m[k]
        methods[name] = out
    return {"meta": meta, "methods": methods}


def main(argv: list[str] | None = None) -> int:
    root = Path(__file__).resolve().parents[2]
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--results", type=Path, default=root / "eval" / "results")
    ap.add_argument("--out", type=Path, default=root / "web" / "public" / "eval-data")
    a = ap.parse_args(argv)
    a.out.mkdir(parents=True, exist_ok=True)
    for run in RUNS:
        data = convert(json.loads((a.results / f"{run}.json").read_text()))
        (a.out / f"{run}.json").write_text(json.dumps(data, indent=1) + "\n")
        print(f"{run}: {len(data['methods'])} methods -> {a.out / (run + '.json')}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
