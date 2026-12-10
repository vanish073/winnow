"""Copy the headline evaluation results into the dashboard's eval page (docs/SEARCH.md section 4).

Reads eval/results/<dataset>-<split>.json and writes web/public/eval-data/<dataset>-<split>.json with
the fields the page draws: the run's identity (dataset, split, spec, commit, date, sizes) and each
method's points and summary. Numbers only; no video, frames or labels.

    uv run python -m winnow_eval.web_eval_data [--results eval/results] [--out web/public/eval-data]
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path

RUNS = ("nexar-test", "nexar-tune")
META = ("dataset", "split", "spec_version", "commit", "date", "videos", "events", "partial")
POINT = ("bytes_fraction", "recall", "recall_low", "recall_high")


def convert(src: dict) -> dict:
    meta = {k: src["meta"][k] for k in META if k in src["meta"]}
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
