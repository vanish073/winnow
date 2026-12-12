"""Run every baseline on one dataset split and write the curve (SPEC sections 5 and 9).

    python -m winnow_eval.run_curve --dataset nexar --split tune \
        --meta /mnt/d/winnow-data/nexar/meta --derived /mnt/d/winnow-data/derived/nexar \
        --winnow-logs /mnt/d/winnow-data/derived/nexar-edge --edge ../edge/build-dev/winnow_edge

Datasets: `nexar`, and the synthetic continuous drives `nexar-cont1` / `nexar-cont4` (SPEC 11), built
from the Nexar clips of the split; for those, --derived and --winnow-logs point at the Nexar files.

With --winnow-logs and --edge, Winnow is scored too: `winnow_edge risk` with its default (tuned)
settings on the split's replay logs from `winnow_eval.run_edge`, swept over its score threshold.

Writes results/<dataset>-<split>.{json,md} and results/figures/<dataset>-<split>-{light,dark}.png.
Running on `test` also appends a line to results/TEST_RUNS.md (SPEC section 8).
"""

import argparse
import datetime as dt
import json
import statistics
import subprocess
import sys
import tempfile
from pathlib import Path

from winnow_eval import cont_drives, nexar
from winnow_eval.baselines import frame_diff, random_windows, upload_all
from winnow_eval.curves import (Point, auc_at, bootstrap, fa_per_vehicle_day, points_from_scores, recall_at_budget,
                                recall_at_fa)
from winnow_eval.scoring import Video, score_selection, total
from winnow_eval.spec import (AUC_MAX_BYTES_FRACTION, BUDGETS, COMPATIBLE_SPEC_VERSIONS, CONT_RATES_PER_HOUR,
                              FA_LIMITS_PER_VEHICLE_DAY, RANDOM_BASELINE_SEEDS, SPEC_VERSION)
from winnow_eval.splits import read_split_file
from winnow_eval.winnow import WINNOW_STAGE0, WINNOW_TRIGGER, run_risk, select, threshold_grid

EVAL_DIR = Path(__file__).resolve().parents[1]
RANDOM_BUDGETS = (0.005, 0.01, 0.02, 0.03, 0.05, 0.075, 0.10, 0.15, 0.20, 0.30, 0.50, 0.75)
FD_QUANTILES = [q / 1000 for q in range(500, 1000, 25)] + [0.98, 0.99, 0.995, 0.998, 0.999, 0.9995, 0.9999]
# Synthetic continuous drives (SPEC 11): dataset -> events per hour. Their clips, logs and threshold
# grids are Nexar's.
CONT_DATASETS = {f"nexar-cont{r}": r for r in CONT_RATES_PER_HOUR}


def base_dataset(dataset: str) -> str:
    return "nexar" if dataset in CONT_DATASETS else dataset


def load(dataset: str, split: str, meta: Path, derived: Path, partial: bool):
    """Videos, features and events of one split of a base dataset (one video per source clip)."""
    if dataset != "nexar":
        raise SystemExit(f"no loader for {dataset!r} yet")
    _, events = nexar.load_train(meta)
    splits = read_split_file(EVAL_DIR / "splits" / f"{dataset}.csv")
    wanted = sorted(v for v, s in splits.items() if s == split)
    videos, features, missing = {}, {}, []
    for vid in wanted:
        path = derived / f"{vid}.json"
        if not path.exists():
            missing.append(vid)
            continue
        rec = json.loads(path.read_text())
        if rec["spec_version"] not in COMPATIBLE_SPEC_VERSIONS:
            raise SystemExit(f"{path}: prepared under spec {rec['spec_version']}, current is {SPEC_VERSION}")
        videos[vid] = Video(dataset, vid, tuple(rec["segment_bytes"]))
        features[vid] = (rec["frame_diff"]["times"], rec["frame_diff"]["mad"])
    if missing and not partial:
        raise SystemExit(f"{len(missing)} {split} videos not prepared (e.g. {missing[:3]}); use --partial to run anyway")
    by_video: dict = {}
    for e in events:
        if e.video_id in videos:
            by_video.setdefault(e.video_id, []).append(e)
    return videos, features, by_video, len(wanted)


def sweep_summary(sweep, ids, fa=False):
    pts = points_from_scores(sweep, ids)
    points = [{"knob": p.knob, "bytes_fraction": p.bytes_fraction, "recall": p.recall} for p in pts]
    if fa:
        for p in points:
            t = total(sweep[p["knob"]][v] for v in ids)
            p["false_alarms"] = t.false_alarm_clips
            p["fa_per_vehicle_day"] = fa_per_vehicle_day(t.false_alarm_clips, t.seconds)
    return {
        "points": points,
        "summary_ci": {
            **{f"recall@{b:g}": vars(bootstrap(sweep, lambda pts, b=b: recall_at_budget(pts, b))) for b in BUDGETS},
            f"auc@{AUC_MAX_BYTES_FRACTION:g}": vars(bootstrap(sweep, auc_at)),
        },
    }


def run(videos, features, events, thresholds=None, traces=None, winnow_thresholds=None, fa=False):
    """thresholds: frame-differencing grid; None derives it from these (tune) videos.
    traces: Winnow risk traces (None: Winnow not scored); winnow_thresholds likewise.
    fa: also report false alarms per vehicle-day for every point (SPEC 11)."""
    results = {}

    t = total(score_selection(videos, events, upload_all(videos)).values())
    results["upload_all"] = {"points": [{"knob": None, "bytes_fraction": t.bytes_fraction, "recall": t.recall}]}

    rand_points = []
    for b in RANDOM_BUDGETS:
        recalls, fracs, fas = [], [], []
        for seed in range(RANDOM_BASELINE_SEEDS):
            tt = total(score_selection(videos, events, random_windows(videos, b, seed)).values())
            recalls.append(tt.recall)
            fracs.append(tt.bytes_fraction)
            fas.append(fa_per_vehicle_day(tt.false_alarm_clips, tt.seconds))
        recalls.sort()
        rand_points.append({
            **({"fa_per_vehicle_day": statistics.fmean(fas)} if fa else {}),
            "knob": b,
            "bytes_fraction": statistics.fmean(fracs),
            "recall": statistics.fmean(recalls),
            "recall_low": recalls[int(0.025 * (len(recalls) - 1))],
            "recall_high": recalls[int(round(0.975 * (len(recalls) - 1)))],
        })
    results["random"] = {"points": rand_points, "seeds": RANDOM_BASELINE_SEEDS}

    if thresholds is None:
        all_mad = sorted(x for _, mad in features.values() for x in mad)
        thresholds = sorted({round(all_mad[min(len(all_mad) - 1, int(q * len(all_mad)))], 4) for q in FD_QUANTILES})
    sweep = {th: score_selection(videos, events, frame_diff(videos, features, th)) for th in thresholds}
    ids = sorted(videos)
    results["frame_diff"] = sweep_summary(sweep, ids, fa)

    if traces is not None:
        if winnow_thresholds is None:
            winnow_thresholds = threshold_grid(traces)
        sweep = {th: score_selection(videos, events, select(videos, traces, th, WINNOW_TRIGGER))
                 for th in winnow_thresholds}
        results["winnow"] = sweep_summary(sweep, ids, fa)

    for name, r in results.items():
        pts = [Point(p["knob"] or 0.0, p["bytes_fraction"], p["recall"]) for p in r["points"]]
        r["summary"] = {**{f"recall@{b:g}": recall_at_budget(pts, b) for b in BUDGETS},
                        f"auc@{AUC_MAX_BYTES_FRACTION:g}": auc_at(pts)}
        if fa and name != "upload_all":
            fpts = [(p["fa_per_vehicle_day"], p["recall"]) for p in r["points"]]
            r["summary"].update({f"recall@fa{x:g}": recall_at_fa(fpts, x) for x in FA_LIMITS_PER_VEHICLE_DAY})
    return results


def markdown(meta: dict, results: dict) -> str:
    cols = [f"recall@{b:g}" for b in BUDGETS] + [f"auc@{AUC_MAX_BYTES_FRACTION:g}"]
    head = "| Method | " + " | ".join(c.replace("recall@", "Recall@").replace("auc@", "AUC@") for c in cols) + " |"
    lines = [
        f"# {meta['dataset']} / {meta['split']}",
        "",
        f"Spec {meta['spec_version']}, commit `{meta['commit']}`, {meta['date']}. "
        f"{meta['videos']} videos, {meta['events']} events"
        + (f", **PARTIAL: {meta['videos']} of {meta['videos_in_split']} prepared**" if meta["partial"] else "") + ".",
        "",
        head,
        "|---" * (len(cols) + 1) + "|",
    ]
    for name, r in results.items():
        cells = []
        for c in cols:
            v = r["summary"][c]
            ci = r.get("summary_ci", {}).get(c)
            cells.append(f"{v:.3f}" + (f" [{ci['low']:.3f}, {ci['high']:.3f}]" if ci else ""))
        lines.append(f"| {name} | " + " | ".join(cells) + " |")
    lines += ["", "Brackets: 95% bootstrap interval over videos (SPEC 9). Random: mean over "
              f"{RANDOM_BASELINE_SEEDS} seeds; its seed interval is in the JSON."]
    fa = any("fa_per_vehicle_day" in p for r in results.values() for p in r["points"])
    if fa:
        d = meta["drives"]
        lines += ["", f"**Synthetic** (SPEC 11): {d['count']} drives of Nexar {meta['split']} clips, "
                  f"{d['positives_per_drive']} positives each, {d['achieved_events_per_hour']:.2f} events per hour, "
                  f"{d['drive_hours_total']:.1f} h in all; {d['positives_left_out']} positives left out. Drives share "
                  "their negative clips, so the bootstrap over drives understates the uncertainty.",
                  "", "| Method | " + " | ".join(f"Recall@FA≤{x:g}/day" for x in FA_LIMITS_PER_VEHICLE_DAY) + " |",
                  "|---" * (len(FA_LIMITS_PER_VEHICLE_DAY) + 1) + "|"]
        for name, r in results.items():
            if name != "upload_all":
                lines.append(f"| {name} | " + " | ".join(f"{r['summary'][f'recall@fa{x:g}']:.3f}"
                                                         for x in FA_LIMITS_PER_VEHICLE_DAY) + " |")
    lines += ["", "## All points", "", "| Method | Knob | Bytes fraction | Recall |" + (" FA/vehicle-day |" if fa else ""),
              "|---|---|---|---|" + ("---|" if fa else "")]
    for name, r in results.items():
        for p in r["points"]:
            knob = "" if p["knob"] is None else f"{p['knob']:g}"
            extra = f" {p['fa_per_vehicle_day']:.2f} |" if "fa_per_vehicle_day" in p else (" |" if fa else "")
            lines.append(f"| {name} | {knob} | {p['bytes_fraction']:.4f} | {p['recall']:.3f} |" + extra)
    return "\n".join(lines) + "\n"


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dataset", required=True)
    ap.add_argument("--split", required=True, choices=["tune", "test"])
    ap.add_argument("--meta", required=True, type=Path)
    ap.add_argument("--derived", required=True, type=Path)
    ap.add_argument("--partial", action="store_true", help="allow unprepared videos (output marked PARTIAL)")
    ap.add_argument("--winnow-logs", type=Path, help="replay logs of this split (winnow_eval.run_edge)")
    ap.add_argument("--edge", type=Path, help="winnow_edge binary, for its risk subcommand")
    args = ap.parse_args(argv)
    if (args.winnow_logs is None) != (args.edge is None):
        raise SystemExit("--winnow-logs and --edge go together")

    base = base_dataset(args.dataset)
    cont = args.dataset in CONT_DATASETS
    if cont and args.partial:
        raise SystemExit("continuous drives need every clip of the split (no --partial)")
    videos, features, events, n_split = load(base, args.split, args.meta, args.derived, args.partial)
    commit = subprocess.run(["git", "rev-parse", "--short", "HEAD"], capture_output=True, text=True,
                            cwd=EVAL_DIR).stdout.strip() or "unknown"
    meta = {
        "dataset": args.dataset, "split": args.split, "spec_version": SPEC_VERSION, "commit": commit,
        "date": dt.date.today().isoformat(), "videos": len(videos), "videos_in_split": n_split,
        "events": sum(len(v) for v in events.values()), "partial": len(videos) < n_split,
    }
    if meta["events"] == 0:
        raise SystemExit("no events among the loaded videos: recall is undefined")
    traces = None
    if args.winnow_logs is not None:
        manifest = json.loads((args.winnow_logs / "manifest.json").read_text())
        if manifest["split"] != args.split or manifest["dataset"] != base:
            raise SystemExit(f"{args.winnow_logs} holds {manifest['dataset']}/{manifest['split']} logs")
        logs = [args.winnow_logs / f"{v}.jsonl" for v in sorted(videos)]
        missing = [p for p in logs if not p.exists()]
        if missing:
            raise SystemExit(f"{len(missing)} replay logs missing (e.g. {missing[:3]})")
        version = subprocess.run([str(args.edge), "--version"], check=True, capture_output=True,
                                 text=True).stdout.strip()
        with tempfile.TemporaryDirectory() as tmp:
            traces = run_risk(args.edge, logs, Path(tmp) / "risk.jsonl", [], stage0=WINNOW_STAGE0)
        meta["winnow"] = {"replay": manifest, "edge_version": version, "risk_options": "defaults",
                          "stage0": WINNOW_STAGE0, "trigger": WINNOW_TRIGGER}
    if cont:
        drives = cont_drives.build_drives({v: x.n_segments for v, x in videos.items()}, sorted(events),
                                          sorted(set(videos) - set(events)), CONT_DATASETS[args.dataset])
        videos, features, events, traces = cont_drives.compose(args.dataset, drives, videos, features, events, traces)
        hours = sum(v.n_segments for v in videos.values()) / 3600
        meta.update({
            "videos": len(videos), "videos_in_split": len(videos), "events": sum(len(v) for v in events.values()),
            "synthetic": True, "source_clips": n_split,
            "drives": {"rate_per_hour": drives.rate_per_hour, "positives_per_drive": drives.positives_per_drive,
                       "negative_hours": round(drives.negative_hours, 4), "count": len(drives.drives),
                       "positives_left_out": len(drives.left_out), "drive_hours_total": round(hours, 3),
                       "achieved_events_per_hour": round(sum(len(v) for v in events.values()) / hours, 4),
                       "clips": [list(d) for d in drives.drives]},
        })
    thresholds = winnow_thresholds = None
    if args.split == "test" or cont:
        # SPEC 8: every choice comes from tune, including the threshold grids. SPEC 11: the
        # continuous drives use the grids fixed on Nexar tune, on both splits.
        tune = json.loads((EVAL_DIR / "results" / f"{base if cont else args.dataset}-tune.json").read_text())
        if tune["meta"]["partial"] or tune["meta"]["spec_version"] not in COMPATIBLE_SPEC_VERSIONS:
            raise SystemExit("test run needs a complete tune run under the current spec first")
        thresholds = [p["knob"] for p in tune["results"]["frame_diff"]["points"]]
        if traces is not None:
            if "winnow" not in tune["results"] or tune["meta"].get("winnow", {}).get("trigger") != WINNOW_TRIGGER:
                raise SystemExit("test run needs a tune run of the same Winnow first")
            winnow_thresholds = [p["knob"] for p in tune["results"]["winnow"]["points"]]
    results = run(videos, features, events, thresholds, traces, winnow_thresholds, fa=cont)

    out = EVAL_DIR / "results"
    stem = f"{args.dataset}-{args.split}"
    (out / f"{stem}.json").write_text(json.dumps({"meta": meta, "results": results}, indent=1))
    (out / f"{stem}.md").write_text(markdown(meta, results))
    from winnow_eval.plot import plot_curve
    for mode in ("light", "dark"):
        plot_curve(meta, results, out / "figures" / f"{stem}-{mode}.png", mode)
    if args.split == "test":
        with (out / "TEST_RUNS.md").open("a") as f:
            method = "baselines + winnow" if traces is not None else "baselines"
            f.write(f"| {meta['date']} | {commit} | {SPEC_VERSION} | {args.dataset} | {method} | {stem}.json |\n")
    print((out / f"{stem}.md").read_text())
    return 0


if __name__ == "__main__":
    sys.exit(main())
