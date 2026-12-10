"""An illustrative route for the demo drive (docs/SEARCH.md section 1).

The Nexar demo clips have no GPS. To show search by place, the demo drive is given a made-up route:
a fixed polyline of Bengaluru waypoints, driven at a constant 30 km/h, written as the edge's
`--gps` CSV (`t,lat,lon`, one fix a second). The edge runs with `--gps-illustrative`, so every
position stored from it is labelled illustrative. Nothing here describes where any clip was filmed.

    python -m winnow_eval.demo_route --seconds 480 --out route.csv [--start-s 0]

`--start-s` starts the vehicle that many seconds along the route, so a later, separate video can
continue the same trip; times in the file still start at 0 (the video's own media time). At the end
of the polyline the vehicle turns back along it.
"""

from __future__ import annotations

import argparse
import math
import sys
from pathlib import Path

# A made-up loop of waypoints in east Bengaluru (lat, lon). Illustrative only.
WAYPOINTS: list[tuple[float, float]] = [
    (12.97840, 77.64080),
    (12.97190, 77.64120),
    (12.96390, 77.64230),
    (12.95600, 77.63820),
    (12.94780, 77.63090),
    (12.93520, 77.62450),
    (12.92790, 77.62710),
    (12.92180, 77.63600),
    (12.91720, 77.64480),
]
SPEED_MPS = 30 / 3.6
EARTH_M = 6_371_000.0


def metres(a: tuple[float, float], b: tuple[float, float]) -> float:
    """Great-circle distance (haversine)."""
    la1, lo1, la2, lo2 = map(math.radians, (*a, *b))
    h = math.sin((la2 - la1) / 2) ** 2 + math.cos(la1) * math.cos(la2) * math.sin((lo2 - lo1) / 2) ** 2
    return 2 * EARTH_M * math.asin(math.sqrt(h))


def route_length(points: list[tuple[float, float]] = WAYPOINTS) -> float:
    return sum(metres(points[i], points[i + 1]) for i in range(len(points) - 1))


def position(dist: float, points: list[tuple[float, float]] = WAYPOINTS) -> tuple[float, float]:
    """The point `dist` metres along the polyline, turning back at its end (there and back again)."""
    total = route_length(points)
    d = dist % (2 * total)
    if d > total:
        d = 2 * total - d
    for i in range(len(points) - 1):
        seg = metres(points[i], points[i + 1])
        if d <= seg or i == len(points) - 2:
            a = 0.0 if seg == 0 else min(1.0, d / seg)
            (la1, lo1), (la2, lo2) = points[i], points[i + 1]
            return la1 + a * (la2 - la1), lo1 + a * (lo2 - lo1)
        d -= seg
    return points[-1]


def fixes(seconds: float, start_s: float = 0.0) -> list[tuple[float, float, float]]:
    """One fix a second from t = 0 through the first whole second at or after `seconds`."""
    n = math.ceil(seconds)
    return [(float(t), *position((start_s + t) * SPEED_MPS)) for t in range(n + 1)]


def write_csv(path: Path, rows: list[tuple[float, float, float]]) -> None:
    lines = ["t,lat,lon"] + [f"{t:.1f},{lat:.7f},{lon:.7f}" for t, lat, lon in rows]
    path.write_text("\n".join(lines) + "\n")


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--seconds", type=float, required=True, help="media duration to cover")
    ap.add_argument("--start-s", type=float, default=0.0, help="seconds already driven along the route")
    ap.add_argument("--out", type=Path, required=True)
    a = ap.parse_args(argv)
    rows = fixes(a.seconds, a.start_s)
    write_csv(a.out, rows)
    print(f"{a.out}: {len(rows)} fixes, {route_length() / 1000:.1f} km route, illustrative")
    return 0


if __name__ == "__main__":
    sys.exit(main())
