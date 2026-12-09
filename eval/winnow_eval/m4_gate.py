"""S11 gate (M4): end to end under a byte budget on a network trace, event-to-alert time measured.

    python -m winnow_eval.m4_gate --edge ../edge/build-rel/winnow_edge --ingest <ingest> \
        --tracereplay <tracereplay> --winnowctl <winnowctl> --verifier <verifier> \
        --verifier-model <verifier.onnx> --video drive-pos30m.mp4 --model ../edge/models/winnow_yolo11n_int8.onnx \
        --face-model ... --plate-model ... --trace <trace.csv> --work <empty dir>

docs/VERIFIER.md section 6. Everything runs at real speed on the local stack: the edge replay on one
pinned core (a proxy for a dashcam), the uploader with a day budget through the trace replayer, the
ingest service in S3 + Postgres mode, and the verifier worker on other cores. An SSE client records
when each alert arrives. Prints a JSON report and exits 1 if a check fails.
"""

import argparse
import json
import re
import signal
import sqlite3
import statistics
import subprocess
import sys
import threading
import time
import urllib.request
from datetime import datetime
from pathlib import Path

from winnow_eval.ingest_gate import Stack, free_port, wait_port


def unix(ts: str) -> float:
    """Unix seconds from a Postgres timestamp as winnowctl prints it (RFC 3339)."""
    return datetime.fromisoformat(ts.replace("Z", "+00:00")).timestamp()


class AlertListener(threading.Thread):
    """Reads /v1/alerts/stream and records each alert with its arrival time."""

    def __init__(self, port: int):
        super().__init__(daemon=True)
        self.url = f"http://127.0.0.1:{port}/v1/alerts/stream?after=0"
        self.got: list[tuple[float, dict]] = []
        self.errors = 0
        self.stopped = threading.Event()

    def run(self):
        last = 0
        while not self.stopped.is_set():  # reconnect with the last id if the stream drops
            try:
                req = urllib.request.Request(self.url.replace("after=0", f"after={last}"))
                with urllib.request.urlopen(req, timeout=3600) as r:
                    for raw in r:
                        line = raw.decode().strip()
                        if line.startswith("data: "):
                            a = json.loads(line[6:])
                            self.got.append((time.time(), a))
                            last = a["id"]
            except Exception:  # noqa: BLE001 - keep listening
                if not self.stopped.is_set():
                    self.errors += 1
                time.sleep(0.5)


def pct(xs: list[float], q: float) -> float | None:
    if not xs:
        return None
    xs = sorted(xs)
    k = (len(xs) - 1) * q
    lo, hi = int(k), min(int(k) + 1, len(xs) - 1)
    return xs[lo] + (xs[hi] - xs[lo]) * (k - lo)


def run(args) -> int:
    work = args.work.resolve()
    if work.exists() and any(work.iterdir()):
        raise SystemExit(f"{work} is not empty")
    work.mkdir(parents=True, exist_ok=True)
    name = f"m4{int(time.time())}"
    stack = Stack(args, name)
    env = stack.env
    drive = json.loads(args.video.with_suffix(".json").read_text())
    budget = args.budget_mib << 20
    # The driver presses the button 2 s after labelled events 1, 16 and 31 (docs/VERIFIER.md section 6).
    labelled = [c["event"] for c in drive["clips"] if c.get("event")]
    buttons = [round(labelled[i]["t_end"] + 2.0, 3) for i in (0, 15, 30) if i < len(labelled)]
    stack.sql(f"CREATE SCHEMA {name}")
    procs: dict[str, subprocess.Popen] = {}
    try:
        sport, pport = free_port(), free_port()
        other = ["taskset", "-c", args.other_cpus]
        procs["ingest"] = subprocess.Popen(other + [str(args.ingest)], stdout=(work / "ingest.log").open("w"),
                                           stderr=subprocess.STDOUT, env={**env, "WINNOW_INGEST_ADDR": f"127.0.0.1:{sport}"})
        wait_port(sport)
        procs["proxy"] = subprocess.Popen(
            other + [str(args.tracereplay), "-listen", f"127.0.0.1:{pport}", "-upstream", f"127.0.0.1:{sport}",
             "-trace", str(args.trace), "-speed", "1", "-cut-after", "5s"],
            stdout=(work / "proxy.log").open("w"), stderr=subprocess.STDOUT)
        wait_port(pport)
        listener = AlertListener(sport)
        listener.start()
        vwork = work / "verifier"
        vwork.mkdir()

        def start_verifier():
            procs["verifier"] = subprocess.Popen(
                ["taskset", "-c", args.verifier_cpus, str(args.verifier), "-edge", str(args.edge), "-model",
                 str(args.verifier_model), "-work", str(vwork), "-threads", str(args.verifier_threads)],
                stdout=(work / "verifier.jsonl").open("w"), stderr=(work / "verifier.log").open("w"), env=env)

        if not args.verifier_after_drive:
            start_verifier()
        db = work / "queue.sqlite"
        subprocess.run([str(args.edge), "config-sync", "--db", str(db), "--server", f"http://127.0.0.1:{sport}"],
                       check=True, env=env, stdout=(work / "config-sync.out").open("w"))
        procs["uploader"] = subprocess.Popen(
            other + [str(args.edge), "upload", "--db", str(db), "--server", f"http://127.0.0.1:{pport}", "--budget-mib",
             str(args.budget_mib), "--reserve", str(args.reserve), "--chunk-kib", "256", "--stall-timeout", "10", "--wait", "--log-file",
             str(work / "upload.jsonl")], env=env)

        # The drive, in real time, on one core.
        replay_log = work / "replay.jsonl"
        t0 = time.time()
        rc = subprocess.run(["taskset", "-c", args.edge_cpu, str(args.edge), "replay", "--video", str(args.video),
                             "--model", str(args.model), "--speed", "1", "--detect-fps", "5", "--log", str(replay_log),
                             "--clips", str(work / "clips"), "--face-model", str(args.face_model), "--plate-model",
                             str(args.plate_model), "--upload-db", str(db), "--vehicle-id", "m4-car"]
                            + [x for t in buttons for x in ("--button-at", str(t))],
                            env=env, stdout=(work / "replay.out").open("w"), stderr=subprocess.STDOUT).returncode
        replay_wall_s = time.time() - t0
        batch_start_unix = None
        if args.verifier_after_drive:  # run 3: the verifier as a batch after the drive (docs/VERIFIER.md 6)
            batch_start_unix = time.time()
            start_verifier()

        # Wait for the uploads and verifications to settle.
        deadline = time.time() + args.settle_timeout_s
        while time.time() < deadline:
            con = sqlite3.connect(db)
            open_clips = con.execute("SELECT COUNT(*) FROM clips WHERE state IN ('pending', 'admitted')").fetchone()[0]
            con.close()
            jobs = stack.rows()["verify_jobs"]
            if open_clips == 0 and all(j["state"] in ("done", "failed") for j in jobs):
                break
            time.sleep(2)
        settled = time.time() < deadline
        time.sleep(2)  # the stream polls every 500 ms
        rows = stack.rows()
        objects = stack.objects()

        # Config push (section 6, check 4) on a copy of the queue, with the uploader still running.
        cfg2 = json.loads(subprocess.run([args.winnowctl, "config-publish", "-threshold",
                                          str(rows["edge_configs"][0]["body"]["clip_threshold"]),
                                          "-reason", "M4 gate: config push check"],
                                         check=True, capture_output=True, env=env, text=True).stdout)
        qpush = work / "queue-push.sqlite"
        con = sqlite3.connect(db)
        con.execute(f"VACUUM INTO '{qpush}'")
        con.close()
        sync = json.loads(subprocess.run([str(args.edge), "config-sync", "--db", str(qpush), "--server",
                                          f"http://127.0.0.1:{sport}"], check=True, capture_output=True, env=env,
                                         text=True).stdout)
        push_log = work / "replay-push.jsonl"
        subprocess.run([str(args.edge), "replay", "--video", str(args.video), "--model", str(args.model), "--speed",
                        "0", "--max-seconds", "30", "--detect-fps", "5", "--log", str(push_log), "--clips",
                        str(work / "clips-push"), "--no-blur", "--button-at", "20", "--upload-db", str(qpush),
                        "--vehicle-id", "m4-car"], check=True, env=env, capture_output=True)
    finally:
        if "listener" in locals():
            listener.stopped.set()
        for key in ("uploader", "verifier", "proxy", "ingest"):
            p = procs.get(key)
            if p is not None and p.poll() is None:
                p.send_signal(signal.SIGTERM)
                try:
                    p.wait(timeout=15)
                except subprocess.TimeoutExpired:
                    p.kill()

    # ---- analysis ----
    log = [json.loads(x) for x in replay_log.read_text().splitlines() if x.strip()]
    clock = next(r for r in log if r["type"] == "clock")
    wall0, speed = clock["wall_unix"], clock["speed"]
    config_line = next(r for r in log if r["type"] == "config")
    cut = {r["id"]: r for r in log if r["type"] == "clip"}
    queued = {r["id"]: r for r in log if r["type"] == "queued"}
    con = sqlite3.connect(db)
    q = {r[0]: dict(zip(("queue_id", "sha256", "state", "reason", "bytes", "button"), r)) for r in
         con.execute("SELECT id, sha256, state, reason, bytes, button FROM clips")}
    booked = con.execute("SELECT SUM(booked) FROM ledger").fetchone()[0] or 0
    con.close()
    up = [json.loads(x) for x in (work / "upload.jsonl").read_text().splitlines() if x.strip()]
    offers = [r for r in up if r["type"] == "offer"]
    refused = [r for r in offers if not r["admitted"]]
    proxy_text = (work / "proxy.log").read_text()
    m = re.search(r"bytes_passed=(\d+)", proxy_text)
    wire = int(m.group(1)) if m else None

    server_clips = {c["id"]: c for c in rows["clips"]}
    ver = {v["clip_id"]: v for v in rows["verifications"]}
    alerts = rows["alerts"]
    hard = {h["clip_id"]: h for h in rows["hard_examples"]}
    keys = {o["key"] for o in objects}
    arrived = {a["id"]: t for t, a in listener.got}
    # Edge clip id -> server clip id (sha) through the queue.
    sha_of = {cid: q[r["queue_id"]]["sha256"] for cid, r in queued.items()}

    consistent = True
    for sha, v in ver.items():
        has_conf = any(a["clip_id"] == sha and a["kind"] == "confirmed" for a in alerts)
        if (v["verdict"] == "confirmed") != has_conf:
            consistent = False
        if v["verdict"] == "rejected" and (sha not in hard or hard[sha]["labels_key"] not in keys):
            consistent = False
    for sha, c in server_clips.items():
        if c["button"] and not any(a["clip_id"] == sha and a["kind"] == "driver" for a in alerts):
            consistent = False

    # Event-to-alert, per labelled event inside one alerted clip.
    timed, untimed = [], []
    for clip in drive["clips"]:
        ev = clip.get("event")
        if not ev:
            continue
        best = None
        for cid, c in cut.items():
            sha = sha_of.get(cid)
            if not sha or not (c["start"] <= ev["t_start"] and c["end"] >= ev["t_end"]):
                continue
            for a in alerts:
                if a["clip_id"] == sha and a["id"] in arrived:
                    if best is None or arrived[a["id"]] < best[0]:
                        best = (arrived[a["id"]], a, cid, sha)
        if best is None:
            untimed.append({"source": clip["id"], "t_end": ev["t_end"]})
            continue
        t_arr, a, cid, sha = best
        t_end_wall = wall0 + ev["t_end"] / speed
        win_end_wall = wall0 + cut[cid]["want_end"] / speed
        q_wall = queued[cid]["wall_unix"]
        rec = unix(server_clips[sha]["created_at"])
        verified = unix(ver[sha]["verified_at"]) if sha in ver else None
        alert_made = unix(a["created_at"])
        timed.append({
            "source": clip["id"], "kind": a["kind"], "event_to_alert_s": round(t_arr - t_end_wall, 2),
            "stages_s": {
                "to_window_end": round(win_end_wall - t_end_wall, 2),
                "blur": round(q_wall - win_end_wall, 2),
                "queue_and_upload": round(rec - q_wall, 2),
                "wait_for_batch": None if a["kind"] == "driver" or batch_start_unix is None
                else round(max(0.0, batch_start_unix - rec), 2),
                "verify": None if a["kind"] == "driver" or verified is None
                else round(verified - max(rec, batch_start_unix or rec), 2),
                "to_stream": round(t_arr - alert_made, 2)}})
    e2a = [t["event_to_alert_s"] for t in timed]
    by_kind = {k: [t["event_to_alert_s"] for t in timed if t["kind"] == k] for k in ("driver", "confirmed")}

    push = [json.loads(x) for x in push_log.read_text().splitlines() if x.strip()]
    push_cfg = next((r for r in push if r["type"] == "config"), {})
    con = sqlite3.connect(qpush)
    push_meta = [json.loads(r[0]) for r in con.execute("SELECT meta FROM clips WHERE meta != '' ORDER BY id DESC LIMIT 1")]
    con.close()

    checks = {
        "replay_real_time": rc == 0,
        "settled": settled,
        "ledger_within_budget": booked <= budget,
        "wire_within_budget": wire is not None and wire <= budget,
        "budget_binds": len(refused) >= 1,
        "every_uploaded_clip_verified": len(ver) == len(server_clips) > 0
            and all(j["state"] == "done" for j in rows["verify_jobs"]),
        "alerts_and_hard_examples_match_verdicts": consistent,
        "clips_carry_config_1": config_line["version"] == 1 and all(c["config_version"] == 1 for c in server_clips.values()),
        "event_to_alert_measured": len(timed) >= 1,
        "config_push": cfg2["version"] == 2 and sync["latest_stored"] == 2 and push_cfg.get("version") == 2
            and bool(push_meta) and push_meta[0].get("config") == 2,
    }
    report = {
        "checks": checks, "passed": all(checks.values()),
        "trace": args.trace.name, "trace_is_proxy": args.trace_is_proxy, "video": args.video.name,
        "verifier_model": args.verifier_model.name, "budget_mib": args.budget_mib,
        "replay_wall_s": round(replay_wall_s, 1),
        "clips_cut": len(cut), "clips_queued": len(queued),
        "offers": len(offers), "refused": [{k: r[k] for k in ("id", "value", "bytes", "reason")} for r in refused],
        "uploaded": len(server_clips), "uploaded_bytes": sum(c["bytes"] for c in server_clips.values()),
        "ledger_booked": booked, "wire_bytes": wire, "budget_bytes": budget,
        "verdicts": {v: sum(x["verdict"] == v for x in ver.values()) for v in ("confirmed", "rejected")},
        "verify_run_s": [round(v["run_ms"] / 1000, 1) for v in ver.values()],
        "alerts": {k: sum(a["kind"] == k for a in alerts) for k in ("driver", "confirmed")},
        "hard_examples": len(hard), "events": sum(1 for c in drive["clips"] if c.get("event")),
        "events_timed": len(timed), "events_not_timed": len(untimed),
        "event_to_alert_s": {k: {"n": len(v), "p50": pct(v, 0.5), "p95": pct(v, 0.95),
                                 "mean": statistics.mean(v) if v else None, "values": sorted(v)}
                             for k, v in {"all": e2a, **by_kind}.items()},
        "timed": timed, "stream_reconnects": listener.errors,
        "button_at": buttons, "reserve": args.reserve,
        "verifier": {"cpus": args.verifier_cpus, "threads": args.verifier_threads,
                     "mode": "batch after the drive" if args.verifier_after_drive else "live"},
    }
    if not args.keep:
        subprocess.run([stack.ctl, "sql", f"DROP SCHEMA {name} CASCADE"], env=stack.admin_env, check=False)
        subprocess.run([stack.ctl, "rmbucket"], env=env, check=False)
    print(json.dumps(report, indent=1))
    return 0 if report["passed"] else 1


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for a in ("edge", "ingest", "tracereplay", "winnowctl", "verifier", "verifier-model", "video", "model",
              "face-model", "plate-model", "trace", "work"):
        ap.add_argument(f"--{a}", required=True, type=Path)
    ap.add_argument("--trace-is-proxy", action="store_true", help="say so in the report (not the user's own trace)")
    ap.add_argument("--budget-mib", type=int, default=80)
    ap.add_argument("--verifier-threads", type=int, default=4)
    ap.add_argument("--verifier-after-drive", action="store_true",
                    help="start the verifier only after the replay exits (batch, run 3)")
    ap.add_argument("--reserve", type=float, default=0.15, help="severity reserve fraction (docs/VERIFIER.md 6)")
    ap.add_argument("--edge-cpu", default="2")
    ap.add_argument("--verifier-cpus", default="4-7")
    ap.add_argument("--other-cpus", default="0,1,3", help="ingest, trace replayer and uploader")
    ap.add_argument("--settle-timeout-s", type=float, default=3600)
    ap.add_argument("--pg", default="postgres://winnow:winnow-dev@127.0.0.1:5432/winnow")
    ap.add_argument("--s3", default="127.0.0.1:8333")
    ap.add_argument("--s3-access", default="winnow-dev")
    ap.add_argument("--s3-secret", default="winnow-dev-secret")
    ap.add_argument("--keep", action="store_true")
    return run(ap.parse_args(argv))


if __name__ == "__main__":
    sys.exit(main())
