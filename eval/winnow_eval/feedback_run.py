"""S11: one feedback iteration (docs/VERIFIER.md section 5).

    python -m winnow_eval.feedback_run --edge ../edge/build-rel/winnow_edge --ingest <ingest> \
        --winnowctl <winnowctl> --verifier <verifier> --verifier-model <verifier.onnx> \
        --video drive-mixed30m.mp4 --model ../edge/models/winnow_yolo11n_int8.onnx \
        --face-model ... --plate-model ... --work <empty dir>

Round 1: the edge replays the drive (as fast as possible, blur on) under edge config 1, every clip is
uploaded (no budget: this is about the threshold, not the scheduler) and verified. Then the feedback
rule runs once (`winnowctl feedback -target 0.5 -min-clips 5 -publish`). If it publishes a new
version, round 2 fetches it into a fresh queue and replays the drive under it. Labels (the drive's
`.json`, Nexar tune) are read only here, after the rounds, to report what the change did. Prints a
JSON report.
"""

import argparse
import json
import signal
import sqlite3
import subprocess
import sys
import time
from pathlib import Path

from winnow_eval.ingest_gate import Stack, free_port, wait_port


def covered(window: tuple[float, float], spans: list[tuple[float, float]]) -> bool:
    """SPEC section 3 for clips of one drive: the union of spans covers the whole window."""
    t, end = window
    for a, b in sorted(spans):
        if a > t:
            return False
        t = max(t, b)
        if t >= end:
            return True
    return t >= end


def overlaps(span: tuple[float, float], windows: list[tuple[float, float]]) -> bool:
    return any(a < span[1] and b > span[0] for a, b in windows)


def run_round(args, env, sport: int, stack: Stack, work: Path, tag: str) -> dict:
    db = work / f"queue-{tag}.sqlite"
    sync = json.loads(subprocess.run([str(args.edge), "config-sync", "--db", str(db), "--server",
                                      f"http://127.0.0.1:{sport}"], check=True, capture_output=True, env=env,
                                     text=True).stdout)
    log = work / f"replay-{tag}.jsonl"
    t0 = time.time()
    subprocess.run([str(args.edge), "replay", "--video", str(args.video), "--model", str(args.model), "--speed", "0",
                    "--detect-fps", "5", "--log", str(log), "--clips", str(work / f"clips-{tag}"), "--face-model",
                    str(args.face_model), "--plate-model", str(args.plate_model), "--upload-db", str(db),
                    "--vehicle-id", "feedback-car"], check=True, env=env, stdout=(work / f"replay-{tag}.out").open("w"))
    replay_s = time.time() - t0
    subprocess.run([str(args.edge), "upload", "--db", str(db), "--server", f"http://127.0.0.1:{sport}",
                    "--budget-mib", "100000", "--log-file", str(work / f"upload-{tag}.jsonl")], check=True, env=env)
    deadline = time.time() + args.settle_timeout_s
    while time.time() < deadline:
        if all(j["state"] in ("done", "failed") for j in stack.rows()["verify_jobs"]):
            break
        time.sleep(3)
    lines = [json.loads(x) for x in log.read_text().splitlines() if x.strip()]
    cfg = next(r for r in lines if r["type"] == "config")
    cut = {r["id"]: r for r in lines if r["type"] == "clip" and r.get("bytes", 0) > 0}
    queued = {r["id"]: r for r in lines if r["type"] == "queued"}
    con = sqlite3.connect(db)
    q = {r[0]: (r[1], r[2]) for r in con.execute("SELECT id, sha256, bytes FROM clips")}
    con.close()
    return {"tag": tag, "sync": sync, "config": cfg, "replay_s": replay_s, "cut": cut, "queued": queued,
            "sha_of": {cid: q[r["queue_id"]][0] for cid, r in queued.items()},
            "blurred_bytes": sum(q[r["queue_id"]][1] for r in queued.values())}


def summarize(r: dict, rows: dict, events: list[tuple[float, float]]) -> dict:
    ver = {v["clip_id"]: v for v in rows["verifications"]}
    clips = []
    for cid, c in sorted(r["cut"].items()):
        sha = r["sha_of"].get(cid)
        v = ver.get(sha)
        clips.append({"id": cid, "start": c["start"], "end": c["end"], "value": r["queued"][cid]["value"],
                      "bytes": c["bytes"], "verdict": v["verdict"] if v else None,
                      "verifier_score": v["score"] if v else None,
                      "has_event": overlaps((c["start"], c["end"]), events)})
    spans = [(c["start"], c["end"]) for c in clips]
    conf = [c for c in clips if c["verdict"] == "confirmed"]
    with_event = [c for c in clips if c["has_event"]]
    return {
        "config_version": r["config"]["version"], "clip_threshold": r["config"]["clip_threshold"],
        "replay_s": round(r["replay_s"], 1), "clips": len(clips),
        "cut_bytes": sum(c["bytes"] for c in clips), "blurred_bytes": r["blurred_bytes"],
        "events": len(events), "events_captured": sum(covered(e, spans) for e in events),
        "clips_with_an_event": len(with_event),
        "verified": sum(c["verdict"] is not None for c in clips), "confirmed": len(conf),
        "verifier_vs_labels": {
            "confirmed_with_event": sum(c["has_event"] for c in conf),
            "confirmed_without_event": sum(not c["has_event"] for c in conf),
            "rejected_with_event": sum(c["has_event"] and c["verdict"] == "rejected" for c in clips),
            "rejected_without_event": sum(not c["has_event"] and c["verdict"] == "rejected" for c in clips)},
        "clip_list": clips,
    }


def run(args) -> int:
    work = args.work.resolve()
    if work.exists() and any(work.iterdir()):
        raise SystemExit(f"{work} is not empty")
    work.mkdir(parents=True, exist_ok=True)
    name = f"fb{int(time.time())}"
    stack = Stack(args, name)
    env = stack.env
    drive = json.loads(args.video.with_suffix(".json").read_text())
    events = [(c["event"]["t_start"], c["event"]["t_end"]) for c in drive["clips"] if c.get("event")]
    stack.sql(f"CREATE SCHEMA {name}")
    procs = []
    try:
        sport = free_port()
        procs.append(subprocess.Popen([str(args.ingest)], stdout=(work / "ingest.log").open("w"),
                                      stderr=subprocess.STDOUT, env={**env, "WINNOW_INGEST_ADDR": f"127.0.0.1:{sport}"}))
        wait_port(sport)
        (work / "verifier").mkdir()
        procs.append(subprocess.Popen([str(args.verifier), "-edge", str(args.edge), "-model", str(args.verifier_model),
                                       "-work", str(work / "verifier"), "-threads", "4"], stdout=(work / "verifier.jsonl").open("w"),
                                      stderr=(work / "verifier.log").open("w"), env=env))
        r1 = run_round(args, env, sport, stack, work, "r1")
        rows1 = stack.rows()
        fb = json.loads(subprocess.run([str(args.winnowctl), "feedback", "-target", "0.5", "-min-clips", "5",
                                        "-publish"], check=True, capture_output=True, env=env, text=True).stdout)
        r2 = run_round(args, env, sport, stack, work, "r2") if fb["published"] else None
        rows2 = stack.rows()
    finally:
        for p in procs:
            if p.poll() is None:
                p.send_signal(signal.SIGTERM)
                p.wait(timeout=15)
    report = {"video": args.video.name, "synthetic": drive.get("synthetic"), "split": drive.get("split"),
              "verifier_model": args.verifier_model.name, "feedback": fb,
              "round1": summarize(r1, rows1, events), "round2": summarize(r2, rows2, events) if r2 else None}
    if not args.keep:
        subprocess.run([stack.ctl, "sql", f"DROP SCHEMA {name} CASCADE"], env=stack.admin_env, check=False)
        subprocess.run([stack.ctl, "rmbucket"], env=env, check=False)
    print(json.dumps(report, indent=1))
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for a in ("edge", "ingest", "winnowctl", "verifier", "verifier-model", "video", "model", "face-model",
              "plate-model", "work"):
        ap.add_argument(f"--{a}", required=True, type=Path)
    ap.add_argument("--settle-timeout-s", type=float, default=7200)
    ap.add_argument("--pg", default="postgres://winnow:winnow-dev@127.0.0.1:5432/winnow")
    ap.add_argument("--s3", default="127.0.0.1:8333")
    ap.add_argument("--s3-access", default="winnow-dev")
    ap.add_argument("--s3-secret", default="winnow-dev-secret")
    ap.add_argument("--keep", action="store_true")
    return run(ap.parse_args(argv))


if __name__ == "__main__":
    sys.exit(main())
