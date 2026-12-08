"""S9 gate part 3: kill -9 mid-upload resumes without a duplicate (docs/UPLOAD.md section 4).

    python -m winnow_eval.upload_gate kill --edge ../edge/build-rel/winnow_edge \
        --ingest /path/ingest --tracereplay /path/tracereplay \
        --trace /mnt/d/winnow-data/nettrace/ucc5g-ul3000/B_2019.12.16_07.22.43.csv --work DIR

Starts the real ingest server and the trace replayer, queues clips of random bytes, and runs the real
client through the replayer. The client is killed with SIGKILL at random moments and restarted, until
at least --min-kills kills have landed in the middle of a chunk (the server logged a chunk body cut
short), then it runs to the end. Checks:
- the server holds every clip exactly once, byte-identical, and no upload is left open;
- every clip is done in the client's queue;
- uplink bytes through the replayer minus the clip bytes stay within, per kill, one chunk plus
  headers, plus headers for every request;
- the client's ledger booked at least what went through the replayer (the hard cap's accounting
  never undercounts).
Prints a JSON report and exits 1 if a check fails.
"""

import argparse
import hashlib
import json
import math
import os
import random
import re
import signal
import socket
import subprocess
import sqlite3
import sys
import time
from pathlib import Path


def free_port() -> int:
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def wait_port(port: int, timeout: float = 10) -> None:
    end = time.time() + timeout
    while time.time() < end:
        try:
            socket.create_connection(("127.0.0.1", port), 0.2).close()
            return
        except OSError:
            time.sleep(0.05)
    raise SystemExit(f"nothing listening on {port}")


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def cut_chunks(log: Path) -> int:
    return log.read_text().count("chunk cut short") if log.exists() else 0


def kill_run(args) -> int:
    rng = random.Random(args.seed)
    work = args.work
    if work.exists() and any(work.iterdir()):
        raise SystemExit(f"{work} is not empty")
    (work / "clips").mkdir(parents=True)
    env = {**os.environ, "ORT_DISABLE_TELEMETRY": "1"}

    clips = []
    for i in range(args.clips):
        p = work / "clips" / f"clip_{i:02d}.mp4"
        p.write_bytes(rng.randbytes(args.clip_mib << 20))
        clips.append(p)
    db = work / "queue.sqlite"
    for i, p in enumerate(clips):
        severe = i % 4 == 3
        cmd = [str(args.edge), "upload-add", "--db", str(db), "--file", str(p), "--value",
               "0.9" if severe else f"{0.4 + 0.05 * i:.2f}", "--t", str(i)]
        subprocess.run(cmd, check=True, capture_output=True, env=env)

    sport, pport = free_port(), free_port()
    ingest_log = work / "ingest.log"
    proxy_log = work / "proxy.log"
    server = subprocess.Popen([str(args.ingest)], stdout=ingest_log.open("w"), stderr=subprocess.STDOUT,
                              env={**env, "WINNOW_INGEST_ADDR": f"127.0.0.1:{sport}", "WINNOW_INGEST_DATA": str(work / "server")})
    wait_port(sport)
    proxy = subprocess.Popen([str(args.tracereplay), "-listen", f"127.0.0.1:{pport}", "-upstream", f"127.0.0.1:{sport}",
                              "-trace", str(args.trace), "-speed", str(args.speed), "-cut-after", "5s"],
                             stdout=proxy_log.open("w"), stderr=subprocess.STDOUT)
    wait_port(pport)

    up_log = work / "upload.jsonl"
    cmd = [str(args.edge), "upload", "--db", str(db), "--server", f"http://127.0.0.1:{pport}", "--budget-mib", "100000",
           "--chunk-kib", str(args.chunk_kib), "--stall-timeout", "10", "--log-file", str(up_log)]
    kills = mid_chunk = runs = 0
    final_exit = None
    try:
        while True:
            runs += 1
            before = cut_chunks(ingest_log)
            client = subprocess.Popen(cmd, env=env)
            if mid_chunk < args.min_kills:
                time.sleep(rng.uniform(args.kill_min_s, args.kill_max_s))
                if client.poll() is None:
                    client.send_signal(signal.SIGKILL)
                    client.wait()
                    kills += 1
                    time.sleep(0.3)  # let the cut reach the server through the replayer
                    mid_chunk += cut_chunks(ingest_log) > before
                    continue
                final_exit = client.returncode
                if final_exit != 0:
                    raise SystemExit(f"client exited {final_exit} before the kills were done")
                raise SystemExit(f"all clips uploaded after {mid_chunk} mid-chunk kills; add clips or lower --speed")
            final_exit = client.wait(timeout=args.timeout_s)
            break
    finally:
        proxy.send_signal(signal.SIGTERM)
        proxy.wait(timeout=10)
        server.send_signal(signal.SIGTERM)
        server.wait(timeout=10)

    m = re.search(r"bytes_passed=(\d+) cuts=(\d+) refused=(\d+)", proxy_log.read_text())
    passed, cuts, refused = (int(x) for x in m.groups()) if m else (None, None, None)
    objects = sorted(p for p in (work / "server" / "objects").iterdir() if not p.name.endswith(".json"))
    partial = sorted((work / "server" / "partial").glob("*.json"))
    want = {sha256(p): p for p in clips}
    identical = sum(o.name in want and sha256(o) == o.name and o.stat().st_size == want[o.name].stat().st_size
                    for o in objects)
    con = sqlite3.connect(db)
    states = dict(con.execute("SELECT state, COUNT(*) FROM clips GROUP BY state").fetchall())
    booked = con.execute("SELECT SUM(booked) FROM ledger").fetchone()[0]
    con.close()
    lines = [json.loads(x) for x in up_log.read_text().splitlines() if x.strip()]
    fails = sum(r["type"] == "fail" for r in lines)
    clip_bytes = sum(p.stat().st_size for p in clips)
    chunk = args.chunk_kib << 10
    requests = (sum(math.ceil(p.stat().st_size / chunk) for p in clips) + len(clips) + 2 * (runs + fails))
    overhead_allowed = kills * (chunk + 2048) + requests * 2048

    checks = {
        "one_object_per_clip": len(objects) == len(clips) and identical == len(clips),
        "no_open_upload": not partial,
        "all_done_in_queue": states == {"done": len(clips)},
        "client_finished": final_exit == 0,
        "mid_chunk_kills": mid_chunk >= args.min_kills,
        "wire_within_allowance": passed is not None and passed - clip_bytes <= overhead_allowed,
        "ledger_covers_wire": passed is not None and booked is not None and booked >= passed,
    }
    report = {"checks": checks, "passed": all(checks.values()), "clips": len(clips), "clip_mib": args.clip_mib,
              "chunk_kib": args.chunk_kib, "kills": kills, "mid_chunk_kills": mid_chunk, "client_runs": runs,
              "failed_requests": fails, "objects": len(objects), "identical": identical, "open_uploads": len(partial),
              "queue_states": states, "uplink_bytes": passed, "clip_bytes": clip_bytes,
              "wire_overhead_bytes": None if passed is None else passed - clip_bytes,
              "overhead_allowed": overhead_allowed, "ledger_booked": booked, "dead_zone_cuts": cuts,
              "refused": refused, "trace": args.trace.name, "speed": args.speed, "seed": args.seed}
    print(json.dumps(report, indent=1))
    return 0 if report["passed"] else 1


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    k = sub.add_parser("kill")
    k.add_argument("--edge", required=True, type=Path)
    k.add_argument("--ingest", required=True, type=Path)
    k.add_argument("--tracereplay", required=True, type=Path)
    k.add_argument("--trace", required=True, type=Path)
    k.add_argument("--work", required=True, type=Path)
    k.add_argument("--clips", type=int, default=8)
    k.add_argument("--clip-mib", type=int, default=8)
    k.add_argument("--chunk-kib", type=int, default=256)
    k.add_argument("--speed", type=float, default=2.0)
    k.add_argument("--min-kills", type=int, default=20)
    k.add_argument("--kill-min-s", type=float, default=0.3)
    k.add_argument("--kill-max-s", type=float, default=2.5)
    k.add_argument("--timeout-s", type=float, default=1800)
    k.add_argument("--seed", type=int, default=0)
    args = ap.parse_args(argv)
    return kill_run(args)


if __name__ == "__main__":
    sys.exit(main())
