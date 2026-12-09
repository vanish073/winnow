"""S10 gate: edge -> ingest over a replayed trace (docs/INGEST.md section 4).

    python -m winnow_eval.ingest_gate --edge ../edge/build-rel/winnow_edge \
        --ingest /path/ingest --tracereplay /path/tracereplay --winnowctl /path/winnowctl \
        --video drive.mp4 --model ../edge/models/winnow_yolo11n_int8.onnx \
        --face-model ... --plate-model ... --button-at 60 --button-at 420 \
        --trace /mnt/d/winnow-data/nettrace/ucc5g-ul3000/B_2019.12.16_07.22.43.csv --work DIR

Needs the local stack (infra/docker-compose.yml): Postgres and SeaweedFS. The gate gets its own
Postgres schema and S3 bucket, both removed at the end unless --keep.

1. `winnow_edge replay` cuts and blurs clips from the drive and queues them with their meta.
2. The real uploader sends them through the trace replayer to the ingest service in S3 + Postgres
   mode. The service is killed with SIGKILL at random moments, at least --min-kills times while an
   upload is open. Random kills almost always land while the service is reading a chunk, so it also
   kills itself (WINNOW_INGEST_CRASH, --crash) between a chunk's S3 write and its commit, and after
   the finished clip's S3 write before it is recorded. It is restarted whenever it dies.
3. Checks: every queued clip is in S3 once, byte-identical; one clips row each whose fields, events
   and track summaries equal the meta the edge queued; no upload left open.
4. Repeats: the uploader again on the same queue, the clips re-added, a fresh queue of the same
   files (sent with different, minimal meta), a create and an already-accepted chunk sent again by
   hand. The rows and objects must be unchanged.
Prints a JSON report and exits 1 if a check fails.
"""

import argparse
import base64
import hashlib
import http.client
import json
import os
import random
import signal
import socket
import sqlite3
import subprocess
import sys
import time
from pathlib import Path


def free_port() -> int:
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def wait_port(port: int, timeout: float = 30) -> None:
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


class Stack:
    """The gate's schema and bucket, and winnowctl pointed at them."""

    def __init__(self, args, name: str):
        self.ctl = str(args.winnowctl)
        self.admin_env = {**os.environ, "WINNOW_DATABASE_URL": args.pg}
        sep = "&" if "?" in args.pg else "?"
        self.env = {**os.environ, "WINNOW_DATABASE_URL": f"{args.pg}{sep}search_path={name}",
                    "WINNOW_S3_ENDPOINT": args.s3, "WINNOW_S3_ACCESS_KEY": args.s3_access,
                    "WINNOW_S3_SECRET_KEY": args.s3_secret, "WINNOW_S3_BUCKET": name, "ORT_DISABLE_TELEMETRY": "1"}
        self.name = name

    def sql(self, statement: str) -> None:
        subprocess.run([self.ctl, "sql", statement], check=True, env=self.admin_env)

    def rows(self) -> dict:
        return json.loads(subprocess.run([self.ctl, "rows"], check=True, capture_output=True, env=self.env).stdout)

    def objects(self, prefix: str = "") -> list[dict]:
        out = subprocess.run([self.ctl, "objects", "-prefix", prefix], check=True, capture_output=True, env=self.env).stdout
        return [json.loads(x) for x in out.decode().splitlines() if x.strip()]

    def snapshot(self) -> dict:
        return {"rows": self.rows(), "objects": self.objects()}


def clip_row_from_meta(sha: str, size: int, meta: dict) -> dict:
    c = meta["clip"]
    return {"id": sha, "vehicle": meta["vehicle"], "drive": meta["drive"], "object_key": f"clips/{sha}.mp4",
            "bytes": size, "media_start": c["start"], "media_end": c["end"], "triggers": c["triggers"],
            "value": c["value"], "button": c["button"], "config_version": meta.get("config")}


def event_rows_from_meta(sha: str, meta: dict) -> list[dict]:
    return [{"clip_id": sha, "idx": i, "type": e["type"], "track": e["track"], "class": e["class"],
             "t_start": e["start"], "t_end": e["end"], "peak_t": e["peak_t"], "peak": e["peak"]}
            for i, e in enumerate(meta["events"])]


def track_rows_from_meta(sha: str, meta: dict) -> list[dict]:
    return sorted(({"clip_id": sha, "track": t["track"], "class": t["class"], "first_t": t["first"],
                    "last_t": t["last"], "frames": t["frames"], "max_risk": t["max_risk"]} for t in meta["tracks"]),
                  key=lambda r: r["track"])


def send(port: int, method: str, path: str, body: bytes = b"", headers: dict | None = None) -> tuple[int, dict]:
    c = http.client.HTTPConnection("127.0.0.1", port, timeout=60)
    c.request(method, path, body=body, headers=headers or {})
    r = c.getresponse()
    r.read()
    c.close()
    return r.status, {k.lower(): v for k, v in r.getheaders()}


def run(args) -> int:
    rng = random.Random(args.seed)
    work = args.work.resolve()
    if work.exists() and any(work.iterdir()):
        raise SystemExit(f"{work} is not empty")
    work.mkdir(parents=True, exist_ok=True)
    name = f"gate{int(time.time())}{rng.randrange(1 << 16):04x}"
    stack = Stack(args, name)
    env = stack.env

    # 1. The edge cuts, blurs and queues clips.
    db = work / "queue.sqlite"
    replay = [str(args.edge), "replay", "--video", str(args.video), "--model", str(args.model), "--speed", "0",
              "--detect-fps", "5", "--log", str(work / "replay.jsonl"), "--clips", str(work / "clips"),
              "--face-model", str(args.face_model), "--plate-model", str(args.plate_model),
              "--upload-db", str(db), "--vehicle-id", args.vehicle]
    for t in args.button_at:
        replay += ["--button-at", str(t)]
    t0 = time.time()
    subprocess.run(replay, check=True, env=env, stdout=(work / "replay.out").open("w"), stderr=subprocess.STDOUT)
    replay_s = time.time() - t0
    con = sqlite3.connect(db)
    queued = [dict(zip(("path", "sha256", "bytes", "value", "button", "meta"), r)) for r in
              con.execute("SELECT path, sha256, bytes, value, button, meta FROM clips ORDER BY id")]
    con.close()
    blurred = sorted(p for p in (work / "clips").glob("clip_*.mp4") if not p.name.endswith(".raw.mp4"))
    if not queued:
        raise SystemExit("the replay queued no clips")

    stack.sql(f"CREATE SCHEMA {name}")
    server = proxy = None
    try:
        # 2. Upload through the trace replayer while the service is killed and restarted.
        sport, pport = free_port(), free_port()
        ingest_log = (work / "ingest.log").open("a")
        server_env = {**env, "WINNOW_INGEST_ADDR": f"127.0.0.1:{sport}"}

        def start_server(crash: str):
            p = subprocess.Popen([str(args.ingest)], stdout=ingest_log, stderr=subprocess.STDOUT,
                                 env={**server_env, "WINNOW_INGEST_CRASH": crash} if crash else server_env)
            wait_port(sport)
            return p

        server = start_server(args.crash)
        proxy = subprocess.Popen([str(args.tracereplay), "-listen", f"127.0.0.1:{pport}", "-upstream",
                                  f"127.0.0.1:{sport}", "-trace", str(args.trace), "-speed", str(args.speed),
                                  "-cut-after", "5s"], stdout=(work / "proxy.log").open("w"), stderr=subprocess.STDOUT)
        wait_port(pport)
        up_log = work / "upload.jsonl"
        upload = [str(args.edge), "upload", "--db", str(db), "--server", f"http://127.0.0.1:{pport}",
                  "--budget-mib", "100000", "--chunk-kib", str(args.chunk_kib), "--stall-timeout", "10",
                  "--log-file", str(up_log)]
        client = subprocess.Popen(upload, env=env)
        kills = open_at_kill = self_kills = 0
        next_kill = time.time() + rng.uniform(args.kill_min_s, args.kill_max_s)
        deadline = time.time() + args.timeout_s
        while client.poll() is None:
            if time.time() > deadline:
                client.kill()
                raise SystemExit("the uploader did not finish in time")
            time.sleep(0.05)
            if server.poll() is not None:  # it killed itself
                self_kills += 1
                server = start_server(args.crash)
            elif open_at_kill < args.min_kills and time.time() >= next_kill:
                open_now = sum(not u["complete"] for u in stack.rows()["uploads"])
                server.send_signal(signal.SIGKILL)
                server.wait()
                kills += 1
                open_at_kill += open_now > 0
                time.sleep(rng.uniform(0, args.down_max_s))
                server = start_server(args.crash)
                next_kill = time.time() + rng.uniform(args.kill_min_s, args.kill_max_s)
        client_exit = client.returncode
        after_upload = stack.snapshot()
        # The repeats talk to an unarmed service.
        server.send_signal(signal.SIGTERM)
        server.wait(timeout=10)
        server = start_server("")

        # 3. What arrived.
        rows = after_upload["rows"]
        clip_objs = {o["key"]: o for o in after_upload["objects"] if o["key"].startswith("clips/")}
        chunk_objs = [o for o in after_upload["objects"] if o["key"].startswith("chunks/")]
        db_clips = {r["id"]: r for r in rows["clips"]}
        identical = meta_match = events_match = tracks_match = 0
        n_events = n_tracks = 0
        for q in queued:
            sha, p = q["sha256"], Path(q["path"])
            o = clip_objs.get(f"clips/{sha}.mp4")
            identical += o is not None and o["sha256"] == sha == sha256(p) and o["size"] == p.stat().st_size
            meta = json.loads(q["meta"])
            row = {k: v for k, v in db_clips.get(sha, {}).items() if k != "created_at"}
            meta_match += row == clip_row_from_meta(sha, q["bytes"], meta)
            want_e, want_t = event_rows_from_meta(sha, meta), track_rows_from_meta(sha, meta)
            n_events += len(want_e)
            n_tracks += len(want_t)
            events_match += [r for r in rows["events"] if r["clip_id"] == sha] == want_e
            tracks_match += [r for r in rows["track_summaries"] if r["clip_id"] == sha] == want_t

        # 4. Repeats change nothing.
        rerun = subprocess.run(upload[:-2] + ["--log-file", str(work / "upload-rerun.jsonl")], env=env, timeout=300)
        readd = []
        for q in queued:
            out = subprocess.run([str(args.edge), "upload-add", "--db", str(db), "--file", q["path"], "--value",
                                  str(q["value"])], check=True, capture_output=True, env=env, text=True).stdout
            readd.append(out.strip())
        rerun2 = subprocess.run(upload[:-2] + ["--log-file", str(work / "upload-rerun.jsonl")], env=env, timeout=300)
        db2 = work / "queue2.sqlite"
        for q in queued:
            subprocess.run([str(args.edge), "upload-add", "--db", str(db2), "--file", q["path"], "--value", "0.1"],
                           check=True, capture_output=True, env=env)
        fresh_log = work / "upload-fresh.jsonl"
        fresh = subprocess.run([str(args.edge), "upload", "--db", str(db2), "--server", f"http://127.0.0.1:{sport}",
                                "--budget-mib", "100000", "--log-file", str(fresh_log)], env=env, timeout=300)
        fresh_lines = [json.loads(x) for x in fresh_log.read_text().splitlines() if x.strip()]
        fresh_chunks = sum(r["type"] == "chunk" for r in fresh_lines)
        con = sqlite3.connect(db2)
        fresh_states = dict(con.execute("SELECT state, COUNT(*) FROM clips GROUP BY state").fetchall())
        con.close()
        q0 = queued[0]
        data0 = Path(q0["path"]).read_bytes()
        create_status, create_h = send(sport, "POST", "/v1/uploads", json.dumps(
            {"id": q0["sha256"], "length": len(data0), "meta": {"v": 1, "vehicle": "someone-else"}}).encode(),
            {"Content-Type": "application/json"})
        part = data0[:args.chunk_kib << 10]
        patch_status, _ = send(sport, "PATCH", f"/v1/uploads/{q0['sha256']}", part, {
            "Content-Type": "application/offset+octet-stream", "Upload-Offset": "0",
            "Upload-Checksum": "sha256 " + base64.b64encode(hashlib.sha256(part).digest()).decode()})
        after_repeats = stack.snapshot()
    finally:
        for p in (proxy, server):
            if p is not None and p.poll() is None:
                p.send_signal(signal.SIGTERM)
                p.wait(timeout=10)

    up_lines = [json.loads(x) for x in up_log.read_text().splitlines() if x.strip()]
    ilog = (work / "ingest.log").read_text()
    restarts = ilog.count("ingest listening")
    crashes = {st: ilog.count(f"crash hook stage={st}") for st in ("chunk_put", "final_put")}
    checks = {
        "edge_queued_every_blurred_clip": sorted(Path(q["path"]) for q in queued) == blurred,
        "client_finished": client_exit == 0,
        "kills_with_an_upload_open": open_at_kill >= args.min_kills,
        "self_kills_in_both_windows": all(n >= 1 for n in crashes.values()) and sum(crashes.values()) == self_kills,
        "every_death_restarted": restarts == 1 + kills + self_kills + 1,
        "one_identical_object_per_clip": identical == len(queued) and len(clip_objs) == len(queued),
        "one_clip_row_per_clip_matching_meta": meta_match == len(queued) and len(db_clips) == len(queued),
        "events_match_meta": events_match == len(queued) and len(rows["events"]) == n_events,
        "tracks_match_meta": tracks_match == len(queued) and len(rows["track_summaries"]) == n_tracks,
        "no_upload_left_open": all(u["complete"] for u in rows["uploads"]) and len(rows["uploads"]) == len(queued),
        "reruns_exit_clean": rerun.returncode == 0 and rerun2.returncode == 0 and fresh.returncode == 0,
        "fresh_queue_sends_no_bytes": fresh_chunks == 0 and fresh_states == {"done": len(queued)},
        "create_again_is_complete": create_status == 200 and create_h.get("upload-complete") == "1",
        "accepted_chunk_again_refused": patch_status == 409,
        "repeats_change_nothing": after_repeats == after_upload,
    }
    report = {
        "checks": checks, "passed": all(checks.values()),
        "clips": len(queued), "clip_bytes": sum(q["bytes"] for q in queued), "button_clips": sum(q["button"] for q in queued),
        "events": n_events, "track_summaries": n_tracks, "replay_s": round(replay_s, 1),
        "kills": kills, "kills_with_an_upload_open": open_at_kill, "self_kills": crashes,
        "server_starts": restarts, "crash_spec": args.crash,
        "client_requests_failed": sum(r["type"] == "fail" for r in up_lines),
        "client_chunks": sum(r["type"] == "chunk" for r in up_lines),
        "leftover_chunk_objects": len(chunk_objs), "readd_output": readd,
        "create_again_status": create_status, "patch_again_status": patch_status,
        "trace": args.trace.name, "speed": args.speed, "chunk_kib": args.chunk_kib, "seed": args.seed,
        "video": args.video.name, "button_at": args.button_at,
    }
    if not args.keep:
        subprocess.run([stack.ctl, "sql", f"DROP SCHEMA {name} CASCADE"], env=stack.admin_env, check=False)
        subprocess.run([stack.ctl, "rmbucket"], env=env, check=False)
    print(json.dumps(report, indent=1))
    return 0 if report["passed"] else 1


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--edge", required=True, type=Path)
    ap.add_argument("--ingest", required=True, type=Path)
    ap.add_argument("--tracereplay", required=True, type=Path)
    ap.add_argument("--winnowctl", required=True, type=Path)
    ap.add_argument("--video", required=True, type=Path)
    ap.add_argument("--model", required=True, type=Path)
    ap.add_argument("--face-model", required=True, type=Path)
    ap.add_argument("--plate-model", required=True, type=Path)
    ap.add_argument("--button-at", type=float, action="append", default=[])
    ap.add_argument("--vehicle", default="gate-car")
    ap.add_argument("--trace", required=True, type=Path)
    ap.add_argument("--work", required=True, type=Path)
    ap.add_argument("--pg", default="postgres://winnow:winnow-dev@127.0.0.1:5432/winnow")
    ap.add_argument("--s3", default="127.0.0.1:8333")
    ap.add_argument("--s3-access", default="winnow-dev")
    ap.add_argument("--s3-secret", default="winnow-dev-secret")
    ap.add_argument("--chunk-kib", type=int, default=256)
    ap.add_argument("--speed", type=float, default=4.0)
    ap.add_argument("--min-kills", type=int, default=10)
    ap.add_argument("--kill-min-s", type=float, default=0.5)
    ap.add_argument("--kill-max-s", type=float, default=3.0)
    ap.add_argument("--down-max-s", type=float, default=2.0)
    ap.add_argument("--crash", default="chunk_put:0.03,final_put:0.6",
                    help="WINNOW_INGEST_CRASH for the upload phase; empty = random kills only")
    ap.add_argument("--timeout-s", type=float, default=1800)
    ap.add_argument("--seed", type=int, default=0)
    ap.add_argument("--keep", action="store_true", help="keep the gate's schema and bucket")
    return run(ap.parse_args(argv))


if __name__ == "__main__":
    sys.exit(main())
