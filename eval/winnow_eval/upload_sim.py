"""S9 gate parts 1 and 2 and the scheduler report: the upload simulation (docs/UPLOAD.md section 5).

    python -m winnow_eval.upload_sim pool --meta /mnt/d/winnow-data/nexar/meta \
        --derived /mnt/d/winnow-data/derived/nexar --logs /mnt/d/winnow-data/derived/nexar-edge \
        --edge ../edge/build-rel/winnow_edge --out /mnt/d/winnow-data/derived/upload-sim/pool.json
    python -m winnow_eval.upload_sim run --pool .../pool.json --traces /mnt/d/winnow-data/nettrace \
        --edge ../edge/build-rel/winnow_edge --work /mnt/d/winnow-data/derived/upload-sim/run1 \
        --out results/upload-sim.json
    # S16 (docs/UPLOAD.md section 6): small budgets, and the old reserve rule for comparison
    python -m winnow_eval.upload_sim run ... --budgets 25,50 [--reserve-min-mib 0] --out ...

pool: Winnow's clips on the Nexar tune split at the S7 operating threshold (value = peak risk, size =
duration x 4 Mbit/s). run: the protocol's grid; every run's log is checked for the gate and scored
against the offline optimum. Exits 1 if any gate check fails (gate 2b, a severe clip refused while
severe clips had not used the reserve, is from S16).
"""

import argparse
import itertools
import json
import math
import random
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

from winnow_eval.run_curve import load
from winnow_eval.scoring import segments_for_triggers
from winnow_eval.spec import SEGMENT_SECONDS
from winnow_eval.winnow import WINNOW_STAGE0, rising_triggers, run_risk

OPERATING_THRESHOLD = 0.393624  # edge ClipConfig default: the S7 operating point on Nexar tune
BLUR_BITRATE = 4_000_000        # bits per second of the blurred clip encode
GOP_S = 1.0                     # cutting snaps outward to keyframes: about one GOP more
MIB = 1 << 20
RESERVE_REQUIRED = 12 * MIB     # gate 2b: the room for severe clips the reserve must hold (UPLOAD.md section 6)

GRID = {"uplink_kbps": [1000, 3000], "budget_mib": [100, 500], "arrivals_per_h": [6, 30], "seed": list(range(10))}
DAYS_PER_RUN = 3
BUTTONS_PER_DAY = 2
SIM_OPTS = ["--rtt-ms", "100", "--cut-after", "5", "--retry", "1", "--chunk-kib", "256", "--request-overhead", "2048",
            "--reserve", "0.1", "--severity-risk", "0.8"]


def runs_of(segs: set[int]) -> list[tuple[int, int]]:
    """Contiguous runs [a, b) of segment indices."""
    out, s = [], sorted(segs)
    for i, x in enumerate(s):
        if i == 0 or x != s[i - 1] + 1:
            out.append([x, x + 1])
        else:
            out[-1][1] = x + 1
    return [tuple(r) for r in out]


def clips_of_video(times, risk, n_segments: int, threshold: float) -> list[dict]:
    trig = rising_triggers(times, risk, threshold)
    out = []
    for a, b in runs_of(segments_for_triggers(trig, n_segments)):
        t0, t1 = a * SEGMENT_SECONDS, b * SEGMENT_SECONDS
        peak = max((r for t, r in zip(times, risk) if t0 <= t < t1), default=0.0)
        dur = t1 - t0 + GOP_S
        out.append({"value": round(peak, 6), "duration_s": dur, "bytes": int(dur * BLUR_BITRATE / 8)})
    return out


def build_pool(args) -> int:
    videos, _, _, _ = load("nexar", "tune", args.meta, args.derived, partial=False)
    logs = [args.logs / f"{v}.jsonl" for v in sorted(videos)]
    missing = [p for p in logs if not p.exists()]
    if missing:
        raise SystemExit(f"{len(missing)} tune logs missing (e.g. {missing[0]})")
    with tempfile.TemporaryDirectory() as td:
        traces = run_risk(args.edge, logs, Path(td) / "risk.jsonl", stage0=WINNOW_STAGE0)
    pool = []
    for vid in sorted(videos):
        for c in clips_of_video(traces[vid].times, traces[vid].risk, videos[vid].n_segments, OPERATING_THRESHOLD):
            pool.append({"video": vid, **c})
    seconds = sum(v.n_segments for v in videos.values()) * SEGMENT_SECONDS
    dens = [c["value"] / (c["bytes"] / MIB) for c in pool]
    rec = {"split": "tune", "threshold": OPERATING_THRESHOLD, "videos": len(videos), "seconds": seconds,
           "clips": len(pool), "clips_per_hour_on_tune": len(pool) / seconds * 3600,
           "density_lo": min(dens), "density_hi": max(dens),
           "severe_fraction": sum(c["value"] >= 0.8 for c in pool) / len(pool), "pool": pool}
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(rec))
    print(json.dumps({k: v for k, v in rec.items() if k != "pool"}, indent=1))
    return 0


def trace_len(path: Path) -> float:
    rows = path.read_text().splitlines()[1:]
    t = [float(r.split(",")[0]) for r in rows if r]
    return t[-1] + (t[-1] - t[-2])


def make_days(pool: list[dict], traces: list[Path], arrivals_per_h: float, seed: int):
    """Days (trace order) and clips (day, t, id, value, bytes, button) for one run."""
    rng = random.Random(seed)
    days, clips, cid = [], [], 0
    for d in range(DAYS_PER_RUN):
        order = traces[:]
        rng.shuffle(order)
        days.append(order)
        T = sum(trace_len(p) for p in order)
        t = rng.expovariate(arrivals_per_h / 3600)
        while t < T:
            c = rng.choice(pool)
            clips.append((d, t, cid, c["value"], c["bytes"], 0))
            cid += 1
            t += rng.expovariate(arrivals_per_h / 3600)
        for _ in range(BUTTONS_PER_DAY):
            c = rng.choice(pool)
            clips.append((d, rng.uniform(0, T), cid, c["value"], c["bytes"], 1))
            cid += 1
    clips.sort(key=lambda r: (r[0], r[1]))
    return days, clips


def knapsack(values: list[float], weights: list[int], cap: int, unit: int = 64 << 10) -> float:
    """Exact 0/1 knapsack on weights rounded up to `unit` (so the answer is feasible) - an upper bound
    within one unit per item of the true optimum's capacity use."""
    w = [math.ceil(x / unit) for x in weights]
    c = cap // unit
    best = np.zeros(c + 1)
    for v, wi in zip(values, w):
        if wi <= c:
            best[wi:] = np.maximum(best[wi:], best[:-wi] + v if wi else best + v)
    return float(best[c])


def wire_estimate(b: int, chunk=256 << 10, ovh=2048) -> int:
    return b + (math.ceil(b / chunk) + 2) * ovh


def check_and_score(lines: list[dict], clips, budget: int) -> dict:
    by_id = {c[2]: c for c in clips}
    over = [r for r in lines if r["type"] == "request" and r["sent_today"] > r["budget"]]
    sev_bad, sev_refused_bad, sev_reserve_bad, waiting = [], [], [], None
    for r in lines:
        if r["type"] == "offer" and r["severe"]:
            if r["admitted"]:
                waiting = r
            else:
                if r["committed_before"] + r["need"] <= budget:
                    sev_refused_bad.append(r["id"])
                # Gate 2b, against the requirement (one clip, RESERVE_REQUIRED), never only the
                # scheduler's own reserve: that is the setting under test (bug 87).
                if r["committed_severe_before"] + r["need"] <= max(r["reserve"], RESERVE_REQUIRED):
                    sev_reserve_bad.append(r["id"])
        elif r["type"] == "request" and waiting is not None:
            if not r["severe"]:
                sev_bad.append(waiting["id"])
            waiting = None
        elif r["type"] == "day":
            waiting = None
    done = [r for r in lines if r["type"] == "done"]
    per_day = {}
    for d in sorted({c[0] for c in clips}):
        day_clips = [c for c in clips if c[0] == d]
        opt = knapsack([c[3] for c in day_clips], [wire_estimate(c[4]) for c in day_clips], budget)
        got = sum(by_id[r["id"]][3] for r in done if r["arrival_day"] == d)
        per_day[d] = {"value": got, "opt": opt}
    sent = [r["sent_today"] for r in lines if r["type"] == "day_end"]
    sev_lat = [r["t"] - r["arrival_t"] for r in done if r["severe"] and r["day"] == r["arrival_day"]]
    return {
        "gate": {"never_over_budget": not over, "severe_next": not sev_bad, "severe_refused_only_when_full": not sev_refused_bad,
                 "severe_refused_only_when_reserve_used": not sev_reserve_bad},
        "violations": {"over_budget": len(over), "severe_not_next": sev_bad, "severe_refused": sev_refused_bad,
                       "severe_refused_reserve_unused": sev_reserve_bad},
        "value_fraction": sum(v["value"] for v in per_day.values()) / max(1e-9, sum(v["opt"] for v in per_day.values())),
        "budget_used": sum(sent) / (len(sent) * budget) if sent else 0,
        "clips": len(clips), "admitted": sum(r["type"] == "offer" and r["admitted"] for r in lines), "done": len(done),
        "cuts": sum(r["type"] == "cut" for r in lines),
        "severe_offered": sum(r["type"] == "offer" and r["severe"] for r in lines),
        "severe_admitted": sum(r["type"] == "offer" and r["severe"] and r["admitted"] for r in lines),
        "queued_at_end": next((r["queued"] for r in reversed(lines) if r["type"] == "day_end"), 0),
        "severe_upload_s": sorted(sev_lat),
    }


def run_one(edge: Path, work: Path, days, clips, budget_mib: int, dlo: float, dhi: float,
            opts: list[str] = SIM_OPTS) -> list[dict]:
    work.mkdir(parents=True, exist_ok=True)
    (work / "days.csv").write_text("day,trace\n" + "".join(f"{d},{p}\n" for d, order in enumerate(days) for p in order))
    (work / "clips.csv").write_text("day,t,id,value,bytes,button\n" +
                                    "".join(f"{d},{t:.3f},{i},{v},{b},{k}\n" for d, t, i, v, b, k in clips))
    day_h = sum(trace_len(p) for p in days[0]) / 3600
    cmd = [str(edge), "upload-sim", "--days", str(work / "days.csv"), "--clips", str(work / "clips.csv"),
           "--budget-mib", str(budget_mib), "--day-hours", f"{day_h:.4f}", "--density-lo", repr(dlo),
           "--density-hi", repr(dhi), *opts]
    out = subprocess.run(cmd, check=True, capture_output=True, text=True).stdout
    (work / "sim.jsonl").write_text(out)
    return [json.loads(x) for x in out.splitlines() if x.strip()]


def run_grid(args) -> int:
    pool_rec = json.loads(args.pool.read_text())
    pool = pool_rec["pool"]
    dlo, dhi = pool_rec["density_lo"], pool_rec["density_hi"]
    grid = dict(GRID)
    if args.budgets:
        grid["budget_mib"] = [int(x) for x in args.budgets.split(",")]
    opts = SIM_OPTS + (["--reserve-min-mib", repr(args.reserve_min_mib)] if args.reserve_min_mib is not None else [])
    cells, failed = {}, []
    for up, budget, rate, seed in itertools.product(*grid.values()):
        traces = sorted((args.traces / f"ucc5g-ul{up}").glob("*.csv"))
        if len(traces) != 16:
            raise SystemExit(f"expected 16 traces for {up} kbps, found {len(traces)}")
        days, clips = make_days(pool, traces, rate, seed)
        key = f"ul{up}_b{budget}_r{rate}"
        for policy, lo, hi in (("winnow", dlo, dhi), ("greedy", dlo, dlo * (1 + 1e-9))):
            lines = run_one(args.edge, args.work / key / f"s{seed}" / policy, days, clips, budget, lo, hi, opts)
            sc = check_and_score(lines, clips, budget * MIB)
            if not all(sc["gate"].values()):
                failed.append({"cell": key, "seed": seed, "policy": policy, **sc["violations"]})
            cells.setdefault(key, {}).setdefault(policy, []).append(sc)
    summary = {}
    for key, pol in cells.items():
        summary[key] = {}
        for policy, runs in pol.items():
            vf = [r["value_fraction"] for r in runs]
            lat = [x for r in runs for x in r["severe_upload_s"]]
            summary[key][policy] = {
                "value_fraction_mean": float(np.mean(vf)), "value_fraction_min": float(np.min(vf)),
                "budget_used_mean": float(np.mean([r["budget_used"] for r in runs])),
                "clips_per_run": float(np.mean([r["clips"] for r in runs])),
                "done_per_run": float(np.mean([r["done"] for r in runs])),
                "queued_at_end_mean": float(np.mean([r["queued_at_end"] for r in runs])),
                "severe_upload_s_p50": float(np.median(lat)) if lat else None,
                "severe_upload_s_p95": float(np.percentile(lat, 95)) if lat else None,
                "gate_ok_runs": sum(all(r["gate"].values()) for r in runs), "runs": len(runs),
                "gate_2b_failed_runs": sum(not r["gate"]["severe_refused_only_when_reserve_used"] for r in runs),
                "severe_refused": sum(len(r["violations"]["severe_refused"]) for r in runs),
                "severe_offered": sum(r["severe_offered"] for r in runs),
                "severe_admitted": sum(r["severe_admitted"] for r in runs)}
    report = {"protocol": "docs/UPLOAD.md section 5", "pool": {k: v for k, v in pool_rec.items() if k != "pool"},
              "grid": grid, "days_per_run": DAYS_PER_RUN, "sim_options": opts,
              "gate_passed": not failed, "gate_failures": failed, "cells": summary}
    args.out.write_text(json.dumps(report, indent=1) + "\n")
    print(json.dumps({"gate_passed": not failed, "failures": len(failed)}, indent=1))
    for key, pol in summary.items():
        w, g = pol["winnow"], pol["greedy"]
        print(f"{key}: value/opt winnow {w['value_fraction_mean']:.3f} (min {w['value_fraction_min']:.3f}) "
              f"greedy {g['value_fraction_mean']:.3f}; budget used {w['budget_used_mean']:.2f}/{g['budget_used_mean']:.2f}; "
              f"severe p50/p95 {w['severe_upload_s_p50']}/{w['severe_upload_s_p95']} s")
    return 0 if not failed else 1


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("pool")
    p.add_argument("--meta", required=True, type=Path)
    p.add_argument("--derived", required=True, type=Path)
    p.add_argument("--logs", required=True, type=Path)
    p.add_argument("--edge", required=True, type=Path)
    p.add_argument("--out", required=True, type=Path)
    r = sub.add_parser("run")
    r.add_argument("--pool", required=True, type=Path)
    r.add_argument("--traces", required=True, type=Path)
    r.add_argument("--edge", required=True, type=Path)
    r.add_argument("--work", required=True, type=Path)
    r.add_argument("--out", required=True, type=Path)
    r.add_argument("--budgets", help="comma-separated MiB per day in place of the S9 grid's (S16: 25,50)")
    r.add_argument("--reserve-min-mib", type=float, help="passed to the scheduler (default: its own, 12 MiB)")
    args = ap.parse_args(argv)
    return build_pool(args) if args.cmd == "pool" else run_grid(args)


if __name__ == "__main__":
    sys.exit(main())
