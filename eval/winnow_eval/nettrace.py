"""Network traces for the upload replayer and simulation (docs/UPLOAD.md section 3).

    python -m winnow_eval.nettrace ucc5g --zip 5G-production-dataset.zip --uplink-kbps 2000 --out DIR
    python -m winnow_eval.nettrace netlog --csv ride.csv --out ride_trace.csv

Output: one CSV per trace with columns t_s,kbps (piecewise constant; 0 = dead zone).

- ucc5g: the driving file-download traces of Raca et al., MMSys 2020 (github.com/uccmisl/5Gdataset).
  They measure downlink. Only seconds in download state (State "D") are measurements; other seconds
  carry the last measured value forward (0 before the first). A zero during a download is a dead
  zone. Each trace is scaled so the median of its download seconds equals --uplink-kbps: its shape is
  kept, its level is our stated assumption.
- netlog: our own logs (tools/netlog/netlog.sh): one upload test every ~15 s, measured upload kbps,
  or a failure (dead zone). Each result holds until the next test. Not scaled.
"""

import argparse
import csv
import hashlib
import io
import statistics
import sys
import zipfile
from pathlib import Path

UCC5G_SHA256 = "abc729d696b5e0ba34a9c6ed35a851f2868d2b5071be5efb8a49691c23bb1a9b"  # github.com/uccmisl/5Gdataset, 2026-12-07
DRIVING_PREFIX = "5G-production-dataset/Download/Driving/"


def ucc5g_trace(rows: list[dict], uplink_kbps: float) -> list[tuple[float, float]]:
    """(t_s, kbps) per second of one UCC trace, scaled to the stated uplink median."""
    measured = [float(r["DL_bitrate"]) for r in rows if r["State"] == "D" and r["DL_bitrate"] not in ("", "-")]
    if not measured:
        raise ValueError("trace has no download seconds")
    med = statistics.median(measured)
    if med <= 0:
        raise ValueError("median download rate is 0")
    scale = uplink_kbps / med
    out, last = [], 0.0
    for i, r in enumerate(rows):
        if r["State"] == "D" and r["DL_bitrate"] not in ("", "-"):
            last = float(r["DL_bitrate"]) * scale
        out.append((float(i), round(last, 3)))
    return out


def netlog_trace(rows: list[dict]) -> list[tuple[float, float]]:
    """(t_s, kbps) from a netlog.sh CSV: each test's result holds until the next."""
    if not rows:
        raise ValueError("empty netlog")
    t0 = int(rows[0]["unix_ms"])
    out = []
    for r in rows:
        t = (int(r["unix_ms"]) - t0) / 1000.0
        kbps = float(r["kbps"]) if r["ok"] == "1" else 0.0
        if out and t <= out[-1][0]:
            raise ValueError(f"netlog times must increase (at {t} s)")
        out.append((t, kbps))
    return out


def write_trace(path: Path, points: list[tuple[float, float]]) -> None:
    with path.open("w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["t_s", "kbps"])
        for t, k in points:
            w.writerow([f"{t:.3f}", f"{k:.3f}"])


def summary(points: list[tuple[float, float]]) -> dict:
    k = [p[1] for p in points]
    return {"seconds": len(k), "median_kbps": statistics.median(k), "dead_fraction": sum(v == 0 for v in k) / len(k)}


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    u = sub.add_parser("ucc5g")
    u.add_argument("--zip", required=True, type=Path)
    u.add_argument("--uplink-kbps", required=True, type=float)
    u.add_argument("--out", required=True, type=Path)
    n = sub.add_parser("netlog")
    n.add_argument("--csv", required=True, type=Path)
    n.add_argument("--out", required=True, type=Path)
    args = ap.parse_args(argv)

    if args.cmd == "netlog":
        pts = netlog_trace(list(csv.DictReader(args.csv.open())))
        write_trace(args.out, pts)
        print(args.out.name, summary(pts))
        return 0
    got = sha256_file(args.zip)
    if got != UCC5G_SHA256:
        raise SystemExit(f"{args.zip}: sha256 {got}, expected {UCC5G_SHA256}")
    args.out.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(args.zip) as z:
        names = sorted(n for n in z.namelist() if n.startswith(DRIVING_PREFIX) and n.endswith(".csv"))
        for name in names:
            rows = list(csv.DictReader(io.TextIOWrapper(z.open(name), encoding="utf-8")))
            pts = ucc5g_trace(rows, args.uplink_kbps)
            out = args.out / Path(name).name
            write_trace(out, pts)
            print(out.name, summary(pts))
    return 0


if __name__ == "__main__":
    sys.exit(main())
