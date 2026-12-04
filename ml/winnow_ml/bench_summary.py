"""Summarise bench rounds: median p50/p90 per configuration, with the spread across rounds."""

import json
import statistics
import sys
from collections import defaultdict

BUSY_CPU_PCT = 10   # background CPU use (all vCPUs, 2 s before a run) above this marks a busy machine


def summarise(lines: list[str]) -> list[dict]:
    groups = defaultdict(list)
    for line in lines:
        r = json.loads(line)
        groups[(r["model"], r["cpus"], r["spin"])].append(r)
    rows = []
    for (model, cpus, spin), rs in sorted(groups.items()):
        p50 = [r["ms_p50"] for r in rs]
        rows.append({"model": model, "cpus": cpus, "spin": spin, "rounds": len(rs),
                     "ms_p50_median": round(statistics.median(p50), 1), "ms_p50_min": min(p50), "ms_p50_max": max(p50),
                     "ms_p90_median": round(statistics.median(r["ms_p90"] for r in rs), 1),
                     "fps": round(1000 / statistics.median(p50), 1),
                     "busy": max(r.get("bg_cpu_pct", 100) for r in rs) > BUSY_CPU_PCT})
    return rows


def main() -> int:
    rows = summarise([l for l in open(sys.argv[1]) if l.strip()])
    print("| Model | CPUs | Spin | p50 ms (median of rounds) | range | p90 ms | fps | busy machine |")
    print("|---|---|---|---|---|---|---|---|")
    for r in rows:
        print(f"| {r['model']} | {r['cpus']} | {'on' if r['spin'] else 'off'} | {r['ms_p50_median']} | "
              f"{r['ms_p50_min']}–{r['ms_p50_max']} | {r['ms_p90_median']} | {r['fps']} | {'YES' if r['busy'] else 'no'} |")
    return 0


if __name__ == "__main__":
    sys.exit(main())
