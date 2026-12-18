"""M5 data run: the demo's pipeline output, from a fresh schema and bucket (docs/SEARCH.md section 7).

    python -m winnow_eval.demo_run --edge ../edge/build-rel/winnow_edge --ingest <ingest> \
        --winnowctl <winnowctl> --verifier <verifier> --verifier-model <verifier.onnx> \
        --model ../edge/models/winnow_yolo11n_int8.onnx --face-model ... --plate-model ... \
        --meta /mnt/d/winnow-data/nexar/meta --ref /mnt/d/winnow-data/nexar/ref --work <empty dir> [--serve]

1. A new Postgres schema and S3 bucket (never the developer's own data), the ingest service on
   `--port` (the dashboard's dev proxy points at 8080).
2. The demo drive: Nexar `tune` clips, `make_drive --split tune --kind mixed`, about 30 minutes (S17:
   2949 s, cut exactly with `--exact`, for 10 clips; docs/RELEASE.md section 9).
3. `winnow_edge replay` as fast as possible (`--speed 0`, no dropped frames; real time is M4's test)
   with blur, the illustrative route and the fixed start time; its clips are uploaded. Both changed
   after data run 2 (docs/SEARCH.md section 7, docs/BUGS.md #77).
4. The held-back button clip: a separate short replay into its own queue, not sent. The walkthrough's
   step 2 sends it (`walkthrough.json`).
5. The verifier as a batch (`-once`), as deployed.
6. `winnowctl export-snapshot` into `<work>/snapshot`.

Writes `<work>/report.json` and `<work>/walkthrough.json`. With `--serve` the ingest service stays up
for the live walkthrough until interrupted; the schema and bucket are dropped at the end unless
`--keep`.
"""

from __future__ import annotations

import argparse
import json
import os
import signal
import sqlite3
import subprocess
import sys
import time
from collections import Counter
from datetime import datetime, timedelta
from pathlib import Path
from typing import Callable

from winnow_eval.ingest_gate import Stack, wait_port
from winnow_eval.make_drive import probe
from winnow_eval.splits import read_split_file

EVAL_DIR = Path(__file__).resolve().parents[1]
START_TIME = "2026-11-20T08:15:00+05:30"
GAP_S = 60.0
VEHICLE = "demo-car"


def stream_key(p: dict) -> tuple:
    return (p["fps"], p["time_base"], tuple(p["size"]), p["codec"])


def check_drive_split(drive: dict, split_of: dict[str, str]) -> None:
    """Every clip in the drive is from the tune split (docs/BUGS.md #73)."""
    bad = [c["id"] for c in drive["clips"] if split_of.get(c["id"]) != "tune"]
    if drive.get("split") != "tune" or bad:
        raise SystemExit(f"demo drive must be tune clips only; not tune: {bad[:5]}")


def held_clip_id(split_of: dict[str, str], drive_ids: set[str], ref: Path, key: tuple,
                 probe_fn: Callable[[Path], dict] = probe) -> str:
    """The first tune clip in id order that is not in the drive and has the drive's stream format."""
    for vid in sorted(v for v, s in split_of.items() if s == "tune"):
        if vid in drive_ids:
            continue
        path = ref / f"{vid}.mp4"
        if path.exists() and stream_key(probe_fn(path)) == key:
            return vid
    raise SystemExit("no tune clip left for the held-back button clip")


def shifted(start: str, seconds: float) -> str:
    """An RFC 3339 time `seconds` later, keeping its offset."""
    return (datetime.fromisoformat(start) + timedelta(seconds=seconds)).isoformat(timespec="seconds")


def queued(db: Path) -> list[dict]:
    con = sqlite3.connect(db)
    rows = [dict(zip(("sha256", "bytes", "button", "meta"), r))
            for r in con.execute("SELECT sha256, bytes, button, meta FROM clips ORDER BY id")]
    con.close()
    return rows


def placed(index: dict) -> dict:
    """Positions in an exported search.json (`{"rows": [...]}`): how many, how many illustrative, by time of day."""
    rows = index["rows"]
    return {"placed": sum(r["lat"] is not None for r in rows),
            "placed_illustrative": sum(r["lat"] is not None and r["illustrative"] for r in rows),
            "tod": dict(Counter(r["tod"] for r in rows))}


def summary_of(log: Path) -> dict:
    for line in reversed(log.read_text().splitlines()):
        if line.strip():
            r = json.loads(line)
            if r.get("type") == "summary":
                return r
    raise SystemExit(f"{log}: no summary record")


def run(args) -> int:
    work = args.work.resolve()
    if work.exists() and any(work.iterdir()):
        raise SystemExit(f"{work} is not empty")
    work.mkdir(parents=True, exist_ok=True)
    name = f"demo{int(time.time())}"
    stack = Stack(args, name)
    env = stack.env
    url = f"http://127.0.0.1:{args.port}"
    split_of = read_split_file(EVAL_DIR / "splits" / "nexar.csv")
    py = [sys.executable, "-m"]

    # 2. The drive (built before anything starts, so a data problem stops the run early).
    drive_mp4 = work / "demo-drive.mp4"
    subprocess.run(py + ["winnow_eval.make_drive", "--dataset", "nexar", "--split", "tune", "--kind", "mixed",
                         "--minutes", str(args.minutes), "--meta", str(args.meta), "--ref", str(args.ref),
                         "--out", str(drive_mp4), *(["--exact"] if args.exact else [])], check=True)
    drive = json.loads(drive_mp4.with_suffix(".json").read_text())
    check_drive_split(drive, split_of)
    dur = float(drive["duration_s"])
    key = stream_key(probe(drive_mp4))
    held = held_clip_id(split_of, {c["id"] for c in drive["clips"]}, args.ref, key)
    if split_of[held] != "tune":
        raise SystemExit("held clip is not tune")
    held_mp4 = work / "demo-drive-2.mp4"
    held_mp4.symlink_to((args.ref / f"{held}.mp4").resolve())
    held_dur = probe(held_mp4)["duration"]
    subprocess.run(py + ["winnow_eval.demo_route", "--seconds", str(dur), "--out", str(work / "route.csv")], check=True)
    subprocess.run(py + ["winnow_eval.demo_route", "--seconds", str(held_dur), "--start-s", str(dur + GAP_S),
                         "--out", str(work / "route-2.csv")], check=True)

    stack.sql(f"CREATE SCHEMA {name}")
    procs: list[subprocess.Popen] = []
    report: dict = {"schema": name, "drive": {k: drive[k] for k in ("synthetic", "dataset", "split", "kind", "duration_s")},
                    "drive_clips": len(drive["clips"]), "drive_events": sum("event" in c for c in drive["clips"]),
                    "start_time": START_TIME, "route": "illustrative (winnow_eval.demo_route)"}
    try:
        # 1. Ingest.
        procs.append(subprocess.Popen([str(args.ingest)], stdout=(work / "ingest.log").open("w"),
                                      stderr=subprocess.STDOUT, env={**env, "WINNOW_INGEST_ADDR": f"127.0.0.1:{args.port}"}))
        wait_port(args.port)
        queue, held_queue = work / "queue.sqlite", work / "queue-2.sqlite"
        for db in (queue, held_queue):
            subprocess.run([str(args.edge), "config-sync", "--db", str(db), "--server", url], check=True, env=env,
                           capture_output=True)

        # 3. The drive, as fast as possible.
        common = ["--model", str(args.model), "--detect-fps", "5", "--face-model", str(args.face_model),
                  "--plate-model", str(args.plate_model), "--vehicle-id", VEHICLE, "--gps-illustrative"]
        t0 = time.time()
        rc = subprocess.run([str(args.edge), "replay", "--video", str(drive_mp4), "--speed", "0",
                             "--log", str(work / "replay.jsonl"), "--clips", str(work / "clips"), "--upload-db", str(queue),
                             "--gps", str(work / "route.csv"), "--start-time", START_TIME, *common],
                            env=env, stdout=(work / "replay.out").open("w"), stderr=subprocess.STDOUT).returncode
        if rc != 0:
            raise SystemExit(f"replay exited {rc}; see {work / 'replay.out'}")
        s = summary_of(work / "replay.jsonl")
        report["replay"] = {"exit": rc, "wall_s": round(time.time() - t0, 1), "realtime_ok": s.get("realtime_ok"),
                            "lag_ms": s.get("lag_ms"), "frames_dropped": s.get("frames_dropped"),
                            "drop_rate": s.get("drop_rate"), "clips": s.get("clips")}
        subprocess.run([str(args.edge), "upload", "--db", str(queue), "--server", url, "--budget-mib", "100000",
                        "--log-file", str(work / "upload.jsonl")], check=True, env=env)

        # 4. The held-back button clip: cut and blurred, not sent.
        subprocess.run([str(args.edge), "replay", "--video", str(held_mp4), "--speed", "0",
                        "--log", str(work / "replay-2.jsonl"), "--clips", str(work / "clips-2"), "--upload-db",
                        str(held_queue), "--gps", str(work / "route-2.csv"), "--start-time", shifted(START_TIME, dur + GAP_S),
                        "--button-at", f"{held_dur / 2:.3f}", *common],
                       check=True, env=env, stdout=(work / "replay-2.out").open("w"), stderr=subprocess.STDOUT)
        hq = queued(held_queue)
        buttons = [q for q in hq if q["button"]]
        if not buttons:
            raise SystemExit("the held-back replay queued no button clip")

        # 5. The verifier as a batch.
        (work / "verifier").mkdir()
        t1 = time.time()
        subprocess.run([str(args.verifier), "-edge", str(args.edge), "-model", str(args.verifier_model), "-work",
                        str(work / "verifier"), "-threads", "4", "-once"], check=True, env=env,
                       stdout=(work / "verifier.jsonl").open("w"), stderr=(work / "verifier.log").open("w"))
        rows = stack.rows()
        verdicts = Counter(v["verdict"] for v in rows["verifications"])
        report["verifier"] = {"wall_s": round(time.time() - t1, 1), "verdicts": dict(verdicts),
                              "jobs": dict(Counter(j["state"] for j in rows["verify_jobs"]))}
        report["clips"] = {"uploaded": len(rows["clips"]), "queued": len(queued(queue)),
                           "event_types": dict(Counter(e["type"] for e in rows["events"]))}
        report["held_back"] = {"nexar_id_split": split_of[held], "queued": len(hq), "button_clips": len(buttons),
                               "sha256": buttons[0]["sha256"]}

        # 6. The snapshot.
        subprocess.run([str(args.winnowctl), "export-snapshot", "-out", str(work / "snapshot")], check=True, env=env)
        report["snapshot"] = str(work / "snapshot")
        report["clips"].update(placed(json.loads((work / "snapshot" / "search.json").read_text())))
        if report["clips"]["placed"] != report["clips"]["placed_illustrative"]:
            raise SystemExit("a demo clip has a position not labelled illustrative")

        walk = {"api": url, "schema": name,
                "held_upload": [str(args.edge), "upload", "--db", str(held_queue), "--server", url, "--budget-mib",
                                "100000", "--log-file", str(work / "upload-2.jsonl")],
                "held_sha256": buttons[0]["sha256"], "held_all": sorted({q["sha256"] for q in hq})}
        (work / "walkthrough.json").write_text(json.dumps(walk, indent=1) + "\n")
        (work / "report.json").write_text(json.dumps(report, indent=1) + "\n")
        print(json.dumps(report, indent=1))

        if args.serve:
            print(f"serving {url} (schema {name}); the live walkthrough can run now. Ctrl-C or SIGTERM to stop.",
                  flush=True)
            stop = {"now": False}
            signal.signal(signal.SIGTERM, lambda *_: stop.update(now=True))
            try:
                while not stop["now"] and procs[0].poll() is None:
                    time.sleep(1)
            except KeyboardInterrupt:
                pass
    finally:
        for p in procs:
            if p.poll() is None:
                p.send_signal(signal.SIGTERM)
                p.wait(timeout=15)
        if not args.keep:
            subprocess.run([stack.ctl, "sql", f"DROP SCHEMA IF EXISTS {name} CASCADE"], env=stack.admin_env, check=False)
            subprocess.run([stack.ctl, "rmbucket"], env=env, check=False)
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for a in ("edge", "ingest", "winnowctl", "verifier", "verifier-model", "model", "face-model", "plate-model",
              "meta", "ref", "work"):
        ap.add_argument(f"--{a}", required=True, type=Path)
    ap.add_argument("--minutes", type=float, default=30)
    ap.add_argument("--exact", action="store_true", help="cut the drive to exactly --minutes (make_drive --exact)")
    ap.add_argument("--port", type=int, default=8080)
    ap.add_argument("--serve", action="store_true", help="keep the ingest service up for the live walkthrough")
    ap.add_argument("--keep", action="store_true", help="keep the schema and bucket")
    ap.add_argument("--pg", default="postgres://winnow:winnow-dev@127.0.0.1:5432/winnow")
    ap.add_argument("--s3", default="127.0.0.1:8333")
    ap.add_argument("--s3-access", default="winnow-dev")
    ap.add_argument("--s3-secret", default="winnow-dev-secret")
    args = ap.parse_args(argv)
    os.environ.setdefault("ORT_DISABLE_TELEMETRY", "1")
    return run(args)


if __name__ == "__main__":
    sys.exit(main())
