"""Winnow as a method on the curve (SPEC section 5).

The edge program assigns every processed frame a risk: the highest score among the risk events
active at that frame (edge/include/winnow/risk.hpp). Winnow's knob is a score threshold: a trigger
fires when the frame risk exceeds it, at least MIN_TRIGGER_GAP seconds after the previous trigger,
and each trigger becomes the common [t - 15 s, t + 5 s] clip, exactly as for frame differencing.
Policy "retrigger": an event that stays active keeps the risk up, so it re-triggers every 5 s and its
clip grows. Policy "rising": only an upward crossing of the threshold triggers.

Risk traces come from `winnow_edge risk`, which re-runs the tracker and the rules on the replay logs
written by `winnow_eval.run_edge` (one JSON line per log: times, risk, events).
"""

import json
import os
import subprocess
from collections.abc import Mapping, Sequence
from dataclasses import dataclass, field
from pathlib import Path

from winnow_eval.baselines import threshold_triggers
from winnow_eval.scoring import Video, segments_for_triggers
from winnow_eval.spec import MIN_TRIGGER_GAP_SECONDS

# Threshold grid: these quantiles of the positive frame risks on the tune split, plus 0 (any active
# event triggers). The grid is fixed on tune and reused unchanged on test (SPEC 8).
RISK_QUANTILES = [q / 100 for q in range(0, 100, 5)] + [0.97, 0.98, 0.99, 0.995, 0.999]


@dataclass(frozen=True)
class RiskTrace:
    times: tuple[float, ...]
    risk: tuple[float, ...]
    events: tuple[dict, ...] = field(default_factory=tuple)


def parse_risk_lines(lines) -> dict[str, RiskTrace]:
    """{video id: trace} from `winnow_edge risk` output; the id is the log file's stem."""
    out = {}
    for line in lines:
        if not line.strip():
            continue
        rec = json.loads(line)
        vid = Path(rec["log"]).name.removesuffix(".jsonl")
        if vid in out:
            raise ValueError(f"two risk traces for {vid}")
        if len(rec["times"]) != len(rec["risk"]) or len(rec["times"]) != rec["frames"]:
            raise ValueError(f"{vid}: times, risk and frames disagree")
        out[vid] = RiskTrace(tuple(rec["times"]), tuple(rec["risk"]), tuple(rec["events"]))
    return out


def run_risk(edge: Path, logs: Sequence[Path], out: Path, options: Sequence[str] = (), stage0: bool = True,
             workdir: Path | None = None) -> dict[str, RiskTrace]:
    """Run `winnow_edge risk` on the logs with extra tracker/risk options and parse its output."""
    workdir = workdir or out.parent
    listing = workdir / f"{out.stem}.logs.txt"
    listing.write_text("".join(f"{p}\n" for p in logs))
    cmd = [str(edge), "risk", "--logs", str(listing), "--out", str(out), *(["--stage0"] if stage0 else []), *options]
    subprocess.run(cmd, check=True, capture_output=True, text=True, env={**os.environ, "ORT_DISABLE_TELEMETRY": "1"})
    with out.open() as f:
        return parse_risk_lines(f)


TRIGGER_POLICIES = ("retrigger", "rising")

# Winnow as evaluated, chosen on the Nexar tune split (results/nexar-tune-risk-grid-r2.json): the edge
# program's default rule settings, every GOP decoded (Stage 0 off), rising-edge triggers.
WINNOW_STAGE0 = False
WINNOW_TRIGGER = "rising"


def rising_triggers(times: Sequence[float], risk: Sequence[float], threshold: float) -> list[float]:
    """Trigger only where risk rises above the threshold (it was at or below it on the previous frame),
    at least MIN_TRIGGER_GAP apart: one clip per crossing, however long the risk stays high."""
    out: list[float] = []
    prev = 0.0
    for t, r in zip(times, risk, strict=True):
        if r > threshold >= prev and (not out or t - out[-1] >= MIN_TRIGGER_GAP_SECONDS):
            out.append(t)
        prev = r
    return out


def select(videos: Mapping[str, Video], traces: Mapping[str, RiskTrace], threshold: float,
           policy: str = "retrigger") -> dict[str, set[int]]:
    """Segments Winnow uploads at one threshold. Every video needs a trace (no silent gaps).

    retrigger: while risk > threshold, a trigger every MIN_TRIGGER_GAP s (the clip grows with the event).
    rising: a trigger only when risk crosses the threshold upward.
    """
    missing = set(videos) - set(traces)
    if missing:
        raise ValueError(f"{len(missing)} videos have no risk trace (e.g. {sorted(missing)[:3]})")
    if policy not in TRIGGER_POLICIES:
        raise ValueError(f"unknown trigger policy {policy!r}")
    trig = threshold_triggers if policy == "retrigger" else rising_triggers
    return {vid: segments_for_triggers(trig(traces[vid].times, traces[vid].risk, threshold), v.n_segments)
            for vid, v in videos.items()}


def threshold_grid(traces: Mapping[str, RiskTrace]) -> list[float]:
    positive = sorted(r for t in traces.values() for r in t.risk if r > 0)
    if not positive:
        return [0.0]
    grid = {0.0} | {round(positive[min(len(positive) - 1, int(q * len(positive)))], 6) for q in RISK_QUANTILES}
    # A threshold equal to the highest risk would select nothing (triggers need risk > threshold).
    return sorted(g for g in grid if g < positive[-1] or g == 0.0)
