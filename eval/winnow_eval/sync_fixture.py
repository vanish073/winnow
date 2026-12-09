"""S12 gate: build the player's sync fixture through the real edge path (docs/DASHBOARD.md section 5).

    python -m winnow_eval.sync_fixture --edge ../edge/build-rel/winnow_edge \
        --model ../edge/models/winnow_yolo11n_int8.onnx --face-model ... --plate-model ... \
        --drive /mnt/d/winnow-data/synthetic/sync60s.mp4 --work <empty dir> --out ../web/e2e/.fixtures/sync

1. `winnow_edge replay` of the sync drive with clips and blur on and the button at 30 s cuts one clip
   and blurs it (libx264 re-encode), as in the field.
2. `winnow_edge replay --speed 0 --detect-fps 30` of the blurred clip, as the verifier runs it but at
   the full frame rate, gives the edge's `t` for every frame; every decoded frame must be detected.
3. ffmpeg decodes the blurred clip; the barcode of every frame gives its source index.
4. The detections file pairs each `t` with the true box of that source index.

Writes a snapshot in the dashboard's static layout: `clips.json`, `clips/<id>.json`, `clips/<id>.mp4`,
`clips/<id>.dets.jsonl`, plus `truth.json` (per frame: t, source index, box) for the test. Synthetic.
"""

import argparse
import hashlib
import json
import shutil
import subprocess
import sys
from pathlib import Path

import numpy as np

from winnow_eval.make_sync_drive import read_barcode


def run(cmd: list[str], **kw) -> subprocess.CompletedProcess:
    return subprocess.run([str(c) for c in cmd], check=True, capture_output=True, text=True, **kw)


def decode_barcodes(video: Path, path: dict) -> list[int | None]:
    """The source index of every decoded frame (either barcode copy), in decode order."""
    w, h = path["width"], path["height"]
    p = subprocess.Popen(["ffmpeg", "-loglevel", "error", "-i", str(video), "-f", "rawvideo", "-pix_fmt", "gray",
                          "-vsync", "passthrough", "-"], stdout=subprocess.PIPE)
    out = []
    while True:
        buf = p.stdout.read(w * h)
        if len(buf) < w * h:
            break
        g = np.frombuffer(buf, np.uint8).reshape(h, w)
        vals = [read_barcode(g, x, y, path["block"]) for x, y in path["barcodes"]]
        good = [v for v in vals if v is not None]
        out.append(good[0] if good and all(v == good[0] for v in good) else None)
    if p.wait() != 0:
        raise SystemExit("ffmpeg decode failed")
    return out


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for a in ("edge", "model", "face-model", "plate-model", "drive", "work", "out"):
        ap.add_argument(f"--{a}", required=True, type=Path)
    ap.add_argument("--button-at", type=float, default=30.0)
    a = ap.parse_args(argv)
    work = a.work.resolve()
    if work.exists() and any(work.iterdir()):
        raise SystemExit(f"{work} is not empty")
    work.mkdir(parents=True, exist_ok=True)
    env = {"ORT_DISABLE_TELEMETRY": "1", "PATH": "/usr/bin:/bin"}
    path = json.loads(a.drive.with_suffix(".path.json").read_text())

    # 1. Cut and blur, as the edge does.
    run([a.edge, "replay", "--video", a.drive, "--model", a.model, "--speed", "0", "--detect-fps", "5",
         "--log", work / "drive.jsonl", "--clips", work / "clips", "--face-model", a.face_model,
         "--plate-model", a.plate_model, "--button-at", a.button_at], env=env)
    drive_log = [json.loads(x) for x in (work / "drive.jsonl").read_text().splitlines() if x.strip()]
    cut = [r for r in drive_log if r["type"] == "clip" and r.get("bytes")]
    blur = [r for r in drive_log if r["type"] == "blur"]
    if len(cut) != 1 or len(blur) != 1:
        raise SystemExit(f"expected one cut and blurred clip, got {len(cut)} and {len(blur)}")
    clip = work / "clips" / blur[0]["file"]

    # 2. The verifier's replay at the full frame rate: the edge's t for every frame.
    summary = json.loads(run([a.edge, "replay", "--video", clip, "--model", a.model, "--speed", "0",
                              "--detect-fps", "30", "--log", work / "clip.jsonl"], env=env).stdout)
    log = [json.loads(x) for x in (work / "clip.jsonl").read_text().splitlines() if x.strip()]
    video = next(r for r in log if r["type"] == "video")
    if video["fps"] != 30:
        # The player's frame arithmetic uses this rate (bug 65: the edge read 30.05 from the clip).
        raise SystemExit(f"replay video line says {video['fps']} fps, the drive is 30")
    dets = [r for r in log if r["type"] == "det"]
    if not (summary["frames_detected"] == summary["frames_decoded"] == len(dets)):
        raise SystemExit(f"not every frame detected: {summary['frames_decoded']} decoded, "
                         f"{summary['frames_detected']} detected, {len(dets)} det lines")

    # 3. The source index of every frame of the blurred clip.
    src = decode_barcodes(clip, path)
    if len(src) != len(dets):
        raise SystemExit(f"ffmpeg decoded {len(src)} frames, the edge {len(dets)}")
    bad = [i for i, s in enumerate(src) if s is None]
    if bad:
        raise SystemExit(f"{len(bad)} frames have an unreadable barcode, first at {bad[:5]}")
    steps = {src[i + 1] - src[i] for i in range(len(src) - 1)}

    # 4. The snapshot.
    data = clip.read_bytes()
    cid = hashlib.sha256(data).hexdigest()
    out = a.out.resolve()
    if out.exists():
        shutil.rmtree(out)
    (out / "clips").mkdir(parents=True)
    shutil.copy(clip, out / "clips" / f"{cid}.mp4")
    lines = [json.dumps(video)]
    truth = []
    for d, s in zip(dets, src):
        x0, y0, x1, y1 = path["boxes"][s]
        lines.append(json.dumps({"type": "det", "t": d["t"], "boxes": [["car", 1.0, x0, y0, x1, y1]],
                                 "tracks": [[1, "car", True, x0, y0, x1, y1, 0, 0]], "risk": 0}))
        truth.append({"t": d["t"], "src": s, "box": [x0, y0, x1, y1]})
    (out / "clips" / f"{cid}.dets.jsonl").write_text("\n".join(lines) + "\n")
    c = cut[0]
    summary_row = {"id": cid, "vehicle": "sync-gate", "drive": a.drive.stem, "created_at": "2026-12-09T12:00:00Z",
                   "bytes": len(data), "media_start": c["start"], "media_end": c["end"], "triggers": c["triggers"],
                   "value": 0, "button": True, "config_version": None, "status": "pending", "score": None,
                   "threshold": None, "has_dets": True, "alerts": ["driver"], "event_types": []}
    (out / "clips.json").write_text(json.dumps({"clips": [summary_row], "next": ""}, indent=1))
    detail = {**summary_row, "events": [], "tracks": [{"track": 1, "class": "car", "first_t": c["start"],
                                                       "last_t": c["end"], "frames": len(dets), "max_risk": 0}],
              "verification": None, "alert_list": [{"id": 1, "kind": "driver", "created_at": "2026-12-09T12:00:00Z"}]}
    (out / "clips" / f"{cid}.json").write_text(json.dumps(detail, indent=1))
    (out / "truth.json").write_text(json.dumps({"id": cid, "fps": video["fps"], "frames": truth}))
    report = {"clip": cid, "frames": len(dets), "first_t": dets[0]["t"], "last_t": dets[-1]["t"],
              "src_first": src[0], "src_last": src[-1], "src_steps": sorted(steps),
              "clip_window": [c["start"], c["end"]], "blurred_bytes": len(data), "synthetic": True}
    (out / "report.json").write_text(json.dumps(report, indent=1))
    print(json.dumps(report))
    return 0


if __name__ == "__main__":
    sys.exit(main())
